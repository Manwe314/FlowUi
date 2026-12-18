#include "bench/FlowHost.hpp"
#if BENCH_PROFILE
#include "Diagnostics/AgenticReplay.hpp"
#include "Diagnostics/ToolJourney.hpp"
#elif !BENCH_RECORDING
#include "Workloads/FirstUse.hpp"
#endif
#include "FlowUi/Private/Contracts/application/BootstrapContract.hpp"
#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include "Profiles/Operation.hpp"
#include "Workloads/Scene.hpp"
#include "Workloads/Tiles.hpp"
#include "bench/ResultWriter.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <iostream>
#include <optional>

namespace bench {
namespace {
using namespace FlowUi;
using Access = FlowUi::detail::RuntimeTestAccess;

[[nodiscard]] std::uint64_t clockNs() noexcept {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(
			   std::chrono::steady_clock::now().time_since_epoch())
		.count();
}

[[nodiscard]] std::string_view modeName(PresentMode mode) noexcept {
	switch (mode) {
	case PresentMode::Immediate:
		return "immediate";
	case PresentMode::Fifo:
		return "fifo";
	case PresentMode::Mailbox:
		return "mailbox";
	}
	return "unknown";
}

/** Keep the first error even if it is reported asynchronously during shutdown.
 */
struct ErrorEvidence {
	FlowUiError first;
	std::atomic_flag seen{};
	std::atomic_bool validationSkipped{};
	std::atomic_uint32_t warnings{}, diagnosticErrors{};
	bool allowValidationFallback = false;
	void remember(FlowUiError error) noexcept {
		if (error && !seen.test_and_set())
			first = error;
	}
	static void report(void* owner, const ErrorEventView& event) noexcept {
		auto& errors = *static_cast<ErrorEvidence*>(owner);
#if !BENCH_RECORDING
		if (event.kind == ErrorEventKind::BackendDiagnostic &&
			event.error.site == ErrorSite::VulkanDebugDiagnostic) {
			// Vulkan debug messages use ErrorCode::None even at error severity.
			if (event.error.nativeCode & VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT)
				++errors.warnings;
			if (event.error.nativeCode & VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)
				++errors.diagnosticErrors;
		}
		if (errors.allowValidationFallback && event.kind == ErrorEventKind::Resolved &&
			event.error.code == ErrorCode::VulkanFeatureMissing &&
			event.error.site == ErrorSite::VulkanInstanceCreate &&
			event.resolution == ErrorResolution::Skipped &&
			event.nativeMessage.starts_with("VK_LAYER_KHRONOS_validation is unavailable")) {
			errors.validationSkipped = true;
			return;
		}
#endif
		errors.remember(event.error);
	}
};

[[nodiscard]] AppConfig configuration(const Plan& plan, ErrorEvidence& errors) {
	const auto& profile = plan.profile;
	AppConfig config;
	config.window.width = static_cast<int>(plan.workload.width);
	config.window.height = static_cast<int>(plan.workload.height);
	config.window.title = "FlowUi benchmark";
	config.window.resizable = false;
	config.prefer_baked_capacities = false;
	errors.allowValidationFallback = !BENCH_RECORDING && profile.presentMode == "default";
#if BENCH_PROFILE
	config.dev.monitoring.timing.cpuLevel =
		static_cast<devSystems::CpuTimingLevel>(FLOWUI_CONFIG_DEV_TIMING_LEVEL);
	config.dev.enabled = FLOWUI_CONFIG_DEV_CAPTURE_CLAY != 0;
	AgenticReplay::configureObserver(config, plan.hash);
#endif
	config.errors.observer.sink = {&errors, ErrorEvidence::report};
	config.errors.observer.mode = ErrorReportingMode::SinkAndDefault;
	applyRenderer(config, profile);
	return config;
}

/** One host per process. All callbacks borrow this state only on the owner
 * thread. */
template <class Workload>
class FlowHost {
public:
	explicit FlowHost(const Plan& plan) : plan_(plan), writer_(plan) {}

	[[nodiscard]] int run() {
		if (!writer_.open()) {
			std::cerr << "A new output directory is required\n";
			return 2;
		}
		if constexpr (std::same_as<Workload, Scene>) {
			workload_.bind(plan_.workload.id, plan_.variant);
			workload_.setAssetDirectory(plan_.output);
		}
		if (auto prepared = workload_.prepare(plan_.seed); !prepared) {
			errors_.remember(prepared.error());
		} else {
			auto config = configuration(plan_, errors_);
			auto build = [this](AppService& app, UiManager& ui) noexcept -> Status {
				if (!step_ || !step_->begin(clockNs()))
					return app.requestStop();
				if constexpr (std::same_as<Workload, Scene>) {
					if (auto status = workload_.beforeBuild(app, step_->action()); !status)
						return status;
				}
				return workload_.build(ui, step_->action());
			};
			auto setup = [this](AppService& app) noexcept -> Status { return ready(app); };
#if BENCH_RECORDING
			auto status = managed(std::move(config), std::move(build), std::move(setup));
			if (!status)
				errors_.remember(status.error());
#else
			auto result = FlowUi::run(config, build, setup);
			if (const auto* completed = std::get_if<RunCompleted>(&result)) {
				outcome_.retired = true;
				if (!completed->terminalStatus)
					errors_.remember(completed->terminalStatus.error());
			} else if (const auto* rejected = std::get_if<RunRejected>(&result)) {
				errors_.remember(rejected->error);
				outcome_.reason = "launch_rejected";
			} else {
				// A callback driver can retain the borrowed state after run returns.
				// This host requires a blocking native driver. End the owned process.
				std::cerr << "Asynchronous launch unsupported by native host\n";
				std::_Exit(3);
			}
#endif
		}
		const int exitCode = finish();
		workload_.retire();
		return exitCode;
	}

private:
	[[nodiscard]] Status enter() {
		step_.emplace(plan_.levels[next_]);
		evidence_ = {};
		if ((plan_.workload.id == "list.scroll" || plan_.workload.id == "list.filter") &&
			step_->level().intervals)
			evidence_.journey.reserve(step_->level().intervals + 1);
		enteredNs_ = clockNs();
		step_->start(enteredNs_);
		return workload_.enterLevel(step_->level().load);
	}

	[[nodiscard]] Status ready(AppService& app) noexcept try {
		main_ = app.mainWindowId();
		auto status = enter();
		if (!status)
			return status;
		return Access::setFrameObservers(
			app,
			[this](AppService& service, WindowId window) noexcept -> Status {
				if (window != main_ || !step_->layout())
					return service.requestStop();
				return workload_.observe();
			},
			[this](AppService& service, WindowId window) noexcept -> Status {
				return afterDraw(service, window);
			});
	} catch (...) {
		return unexpectedError(FlowUi::detail::currentExceptionError(ErrorSite::AppInitialize));
	}

	[[nodiscard]] Status fail(AppService& app, std::string_view status,
							  std::string_view reason) noexcept {
		if (step_)
			step_->fail(status, reason);
		return app.requestStop();
	}

	[[nodiscard]] Status afterDraw(AppService& app, WindowId window) noexcept try {
		const auto now = clockNs();
		auto& runtime = Access::runtime(app);
		const auto* record = Access::record(runtime, window);
		if (!record || window != main_ || record->pendingPresentationCount ||
			record->acceptedVisibleFrames != record->presentedVisibleFrames ||
			record->presentedVisibleFrames != lastPresented_ + 1)
			return fail(app, "missing_evidence", "ambiguous_presentation");
		lastPresented_ = record->presentedVisibleFrames;
		auto& renderer = Access::renderer(runtime);
		const auto target = renderer.targetSnapshot(record->graphics);
		if (!step_->draws()) {
			const auto hardware = renderer.hardwareSnapshot();
			evidence_.device.assign(hardware.deviceName.begin(),
									std::ranges::find(hardware.deviceName, '\0'));
			evidence_.vendorId = hardware.vendorId;
			evidence_.deviceId = hardware.deviceId;
			evidence_.driverVersion = hardware.driverVersion;
			evidence_.generation = target.targetGeneration;
			evidence_.frameSlots = target.framesInFlight;
			evidence_.mode = BENCH_RECORDING
								 ? "recording"
								 : modeName(renderer.presentationMode(record->graphics));
			evidence_.width = target.activeExtent.width;
			evidence_.height = target.activeExtent.height;
			if (plan_.profile.presentMode != "default" &&
				(plan_.profile.presentMode != evidence_.mode ||
				 plan_.profile.frameSlots != target.framesInFlight))
				return fail(app, "unavailable", "renderer_fallback");
		}
		if (target.targetGeneration != evidence_.generation ||
			target.activeExtent != PixelExtent{plan_.workload.width, plan_.workload.height} ||
			target.availability != FlowUi::detail::renderer::TargetAvailability::Ready)
			return fail(app, "invalid_work", "changed_target");
		if (errors_.seen.test() || errors_.diagnosticErrors)
			return fail(app, "invalid_work", "observed_error");
		const auto diagnostics = app.rendererDiagnostics();
		if (!diagnostics)
			return unexpectedError(diagnostics.error());
		if (diagnostics->lost || diagnostics->lostEventCount ||
			diagnostics->rejectedSubmissionCount || diagnostics->quarantinedSubmissionCount ||
			diagnostics->canceledAttemptCount ||
			diagnostics->completedSubmissionCount > diagnostics->acceptedSubmissionCount)
			return fail(app, "missing_evidence", "renderer_diagnostics");
		evidence_.accepted = diagnostics->acceptedSubmissionCount;
		evidence_.completed = diagnostics->completedSubmissionCount;
		evidence_.outstanding = evidence_.accepted - evidence_.completed;
		evidence_.peakPending = std::max(evidence_.peakPending, evidence_.outstanding);
		// Track when the renderer's completion watermark first reaches the previous
		// level's last submission. Rendering continues throughout recovery.
		if (priorSerial_ && !evidence_.priorSerialReachedNs &&
			diagnostics->highestCompletedSerial >= priorSerial_)
			evidence_.priorSerialReachedNs = now - enteredNs_;
		FrameStamp stamp{now,
						 record->frameNumber,
						 record->lastSubmissionSerial,
						 lastPresented_,
						 step_->action(),
						 workload_.constructed()};
#if BENCH_RECORDING
		// End a controlled CPU turn only after advance() and the completion step.
		recorded_ = stamp;
		return {};
#else
		return accept(app, stamp);
#endif
	} catch (...) {
		return unexpectedError(FlowUi::detail::currentExceptionError(ErrorSite::AppFrameDispatch));
	}

	[[nodiscard]] Status accept(AppService& app, FrameStamp stamp) {
		if constexpr (std::same_as<Workload, Scene>) {
			if (!workload_.producerComplete())
				return fail(app, "missing_evidence", "missing_producer");
			if (auto status = workload_.afterDraw(app); !status)
				return status;
			evidence_.peakBindings = workload_.peakBindings();
			evidence_.uploadedImages = workload_.uploadedImages();
			evidence_.pendingImages = workload_.pendingImages();
			evidence_.capacityRejections = workload_.capacityRejections();
			evidence_.capacityRecovered = workload_.capacityRecovered();
			evidence_.outputSide = workload_.outputSide();
			evidence_.productions = workload_.productions();
			evidence_.replacements = workload_.replacements();
			if (evidence_.journey.capacity() &&
				(step_->phase() == Phase::mark || step_->phase() == Phase::sample))
				evidence_.journey.emplace_back(workload_.modelNs(), workload_.orderDigest(),
											   stamp.actionIndex, 28 * workload_.first(),
											   workload_.first(), workload_.declared(),
											   workload_.visible(), workload_.matching());
		}
		if (!step_->present(stamp))
			return app.requestStop();
		writer_.progressed();
		if (step_->fullChunk() && !writer_.flushChunk(*step_, evidence_.outstanding))
			return fail(app, "missing_evidence", "chunk_writer_backpressure");
		if (step_->phase() != Phase::finished) {
			if constexpr (std::same_as<Workload, Scene>)
				return workload_.inject(app, step_->action(),
										step_->phase() == Phase::sample &&
											step_->action() == step_->level().intervals);
			return {};
		}
#if BENCH_RECORDING
		if (auto verified = inspect(app); !verified)
			return verified;
		if (step_->phase() == Phase::failed)
			return {};
#endif
		evidence_.expectedDigest = workload_.expectedDigest();
		if constexpr (std::same_as<Workload, Scene>) {
			evidence_.declared = workload_.declared();
			evidence_.visible = workload_.visible();
			evidence_.first = workload_.first();
		} else {
			evidence_.declared = evidence_.visible = workload_.constructed();
		}
		if (!writer_.seal(*step_, evidence_))
			return fail(app, "missing_evidence", "write_failed");
		guard_.observe(*step_);
		priorSerial_ = stamp.submissionSerial;
		++outcome_.levelsCompleted;
		step_.reset();
		++next_;
		while (next_ < plan_.levels.size() && guard_.stopped() &&
			   plan_.levels[next_].phase != "recovery") {
			if (!writer_.skipped(plan_.levels[next_], "slow_guard"))
				return unexpectedError(
					makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppFrameDispatch));
			++next_;
		}
		if (next_ == plan_.levels.size()) {
			stopNs_ = clockNs();
			return app.requestStop();
		}
		return enter();
	}

#if BENCH_RECORDING
	/** Outside the timed turn, match every sampled action to its own submission.
	 */
	[[nodiscard]] Status inspect(AppService& app) {
		const auto traces = Access::renderer(Access::runtime(app)).traces();
		evidence_.traces = traces.size();
		const auto batch = plan_.workload.id == "viewport.common" ? 2u : 1u;
		if (traces.size() != batch * step_->draws())
			return fail(app, "missing_evidence", "trace_count");
		for (const auto& trace : traces) {
			evidence_.traceBytes +=
				sizeof(*trace) + trace->primitives.capacity() * sizeof(trace->primitives[0]) +
				trace->clipIntervals.capacity() * sizeof(trace->clipIntervals[0]) +
				trace->resources.capacity() * sizeof(trace->resources[0]);
		}
		const auto stamps = step_->recorder().stamps();
		for (const auto& stamp : stamps) {
			const auto offset = traces.size() - batch * (stamps.size() - stamp.actionIndex);
			const auto& trace = *traces[offset];
			if (batch == 2) {
				const auto& producer = *traces[offset + 1];
				const auto size = step_->level().load;
				if (!producer.offscreen || producer.window != main_ ||
					producer.receipt.serial != stamp.submissionSerial ||
					producer.extent != PixelExtent{size, size} || producer.primitives.size() != 2 ||
					producer.primitives.back().colorRgba8 != 0xff400000u + stamp.actionIndex)
					return fail(app, "missing_evidence", "invalid_producer_trace");
			}
			if (trace.offscreen || !trace.presented || trace.window != main_ ||
				trace.receipt.serial != stamp.submissionSerial)
				return fail(app, "missing_evidence", "trace_identity");
			auto status =
				workload_.verify(trace.primitives, trace.clipIntervals, stamp.actionIndex);
			if (!status) {
				errors_.remember(status.error());
				return fail(app, "invalid_work", workload_.failure());
			}
		}
		evidence_.actualDigest = workload_.actualDigest();
		return {};
	}

	[[nodiscard]] Status managed(AppConfig config, FlowUi::detail::WindowBuild build,
								 FlowUi::detail::AppSetup setup) {
		using namespace FlowUi::detail;
		auto admission = reserveManagedLaunch();
		if (!admission)
			return unexpectedError(admission.error());
		OwnedLaunch launch{.admission = std::move(*admission),
						   .config = std::move(config),
						   .initialBuild = std::move(build),
						   .setup = std::move(setup)};
		auto runtime = prepare(std::move(launch));
		if (!runtime)
			return unexpectedError(runtime.error());
		auto& owner = **runtime;
		if (auto bound = owner.bindOwnerThread(); !bound)
			return bound;
		for (unsigned turn = 0; turn < 512; ++turn) {
			const bool active = step_ && step_->phase() != Phase::failed;
			auto progress =
				owner.advance(active ? FrameOpportunity::Available : FrameOpportunity::None);
			if (auto* status = std::get_if<Status>(&progress)) {
				outcome_.retired = true;
				return *status;
			}
			if (!recorded_)
				continue;
			Access::renderer(owner).advanceCompletions();
			recorded_->timeNs = clockNs();
			const auto stamp = *recorded_;
			recorded_.reset();
			auto& app = Access::service(owner);
			if (auto status = accept(app, stamp); !status) {
				errors_.remember(status.error());
				if (auto stopped = app.requestStop(); !stopped)
					return stopped;
			}
		}
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppFrameDispatch));
	}
	std::optional<FrameStamp> recorded_;
#endif

	[[nodiscard]] int finish() {
		if (outcome_.retired && stopNs_)
			outcome_.stopToRetirementNs = clockNs() - stopNs_;
		outcome_.validationSkipped = errors_.validationSkipped;
		outcome_.warnings = errors_.warnings;
		outcome_.diagnosticErrors = errors_.diagnosticErrors;
		const auto error = errors_.first;
		if (error) {
			outcome_.code = static_cast<unsigned>(error.code);
			outcome_.site = static_cast<unsigned>(error.site);
			outcome_.nativeCode = error.nativeCode;
			outcome_.subject = error.subject;
			outcome_.auxiliary = error.auxiliary;
			outcome_.status = error.code == ErrorCode::FrameCapacityExceeded ||
									  error.code == ErrorCode::RendererCapacityExceeded ||
									  error.code == ErrorCode::StorageCapacityExceeded
								  ? "capacity_rejected"
								  : "invalid_work";
			outcome_.reason = workload_.failure().empty() ? "flowui_error" : workload_.failure();
		} else if (outcome_.diagnosticErrors) {
			outcome_.status = "invalid_work";
			outcome_.reason = "renderer_error";
		} else if (outcome_.retired && next_ == plan_.levels.size()) {
			outcome_.status = guard_.stopped() ? "safety_stop" : "complete";
			outcome_.reason = guard_.stopped() ? "slow_guard" : "";
		}
		if (step_) {
			step_->fail(outcome_.status, outcome_.reason);
			outcome_.status = step_->status();
			outcome_.reason = step_->reason();
			if (!writer_.seal(*step_, evidence_))
				return 4;
			++next_;
		}
		for (; next_ < plan_.levels.size(); ++next_) {
			if (!writer_.skipped(plan_.levels[next_], outcome_.reason))
				return 4;
		}
		if (!writer_.finish(outcome_))
			return 4;
		if (outcome_.status == "complete" || outcome_.reason == "slow_guard")
			return 0;
		std::cerr << outcome_.status << " " << outcome_.reason << " error " << outcome_.code
				  << " site " << outcome_.site << '\n';
		return outcome_.status == "unavailable" ? 3 : 4;
	}

	const Plan& plan_;
	Workload workload_;
	ResultWriter writer_;
	std::optional<Step> step_;
	Evidence evidence_;
	Outcome outcome_;
	ErrorEvidence errors_;
	SlowGuard guard_;
	std::uint64_t lastPresented_{}, priorSerial_{}, enteredNs_{}, stopNs_{};
	std::size_t next_{};
	WindowId main_ = InvalidWindowId;
};
} // namespace

template <class Workload>
int runApplication(const Plan& plan) {
#if BENCH_PROFILE
	if (AgenticReplay::requested())
		return AgenticReplay::run<Workload>(plan);
	if (const auto* mode = std::getenv("FLOWUI_BENCH_TOOL"))
		return ToolJourney::run(plan, mode);
#elif !BENCH_RECORDING
	if (const auto* mode = std::getenv("FLOWUI_BENCH_ASSET"))
		return FirstUse::run(plan, mode);
#endif
	return FlowHost<Workload>(plan).run();
}
template int runApplication<Tiles>(const Plan&);
template int runApplication<Scene>(const Plan&);
} // namespace bench
