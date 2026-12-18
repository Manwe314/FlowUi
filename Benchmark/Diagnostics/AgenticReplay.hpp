#pragma once

#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include "bench/Plan.hpp"
#include "devSystems/DevApplication.hpp"
#include "devSystems/devAgenticWorkflow/AgenticService.hpp"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace bench::AgenticReplay {
using namespace FlowUi;
using namespace FlowUi::devSystems::agentic;
using Access = FlowUi::detail::RuntimeTestAccess;

/** Replay only on explicit admission by the benchmark coordinator. */
[[nodiscard]] inline bool requested() noexcept {
	return std::getenv("FLOWUI_BENCH_DIAGNOSIS") != nullptr;
}

/** Bind the selected runtime observer to this one campaign digest. */
inline void configureObserver(AppConfig& config, std::string_view hash) noexcept {
	const auto* selection = std::getenv("FLOWUI_BENCH_OBSERVER");
	if (!selection || !std::string_view(selection).starts_with(hash))
		return;
	const auto mode = std::string_view(selection).substr(hash.size());
	auto& monitoring = config.dev.monitoring;
	monitoring.timing.cpuLevel = mode == "deep"		 ? devSystems::CpuTimingLevel::Deep
								 : mode == "minimal" ? devSystems::CpuTimingLevel::OnlyFrameTime
								 : mode == "summary" ? devSystems::CpuTimingLevel::Summary
													 : devSystems::CpuTimingLevel::Balanced;
	monitoring.timing.gpuTimingEnabled = mode == "gpu";
	monitoring.memory.level = mode == "memory"
								  ? devSystems::MemoryMonitoringLevel::SubsystemCapacity
								  : devSystems::MemoryMonitoringLevel::Disabled;
	monitoring.errors.level = mode == "errors" ? devSystems::DevErrorCaptureLevel::Causal
											   : devSystems::DevErrorCaptureLevel::Disabled;
}

struct Action {
	std::uint64_t tick, frame, serial, digest, timestamp;
	std::uint32_t count;
};

[[nodiscard]] inline Status invalid() noexcept {
	return unexpectedError(
		makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppFrameDispatch));
}

/** Run a standalone profiled job in a private local store. The ordinary benchmark
 * and developer control runs never open a control endpoint. */
template <class Workload, class PlanType>
[[nodiscard]] int run(const PlanType& plan) {
	const auto& level = plan.levels.front();
	const auto* runId = std::getenv("FLOWUI_BENCH_INSTANCE");
	const auto* commands = std::getenv("FLOWUI_BENCH_FLAGS");
	const auto* compiler = std::getenv("FLOWUI_BENCH_COMPILER");
	const auto* source = std::getenv("FLOWUI_BENCH_SOURCE");
	const auto* digest = std::getenv("FLOWUI_BENCH_FIXTURE");
	const std::string_view mode = std::getenv("FLOWUI_BENCH_DIAGNOSIS");
	if (plan.levels.size() != 1 || !level.intervals || !runId || !commands || !compiler ||
		!source || !digest ||
		(mode != "performance" && mode != "memory" && mode != "visual" && mode != "verify"))
		return 2;
	Workload workload;
	if constexpr (requires(const PlanType& parsed) {
					  workload.bind(parsed.workload.id, parsed.variant);
				  })
		workload.bind(plan.workload.id, plan.variant);
	if (!workload.prepare(plan.seed) || !workload.enterLevel(level.load))
		return 4;
	std::vector<Action> actions;
	actions.reserve(level.intervals);
	AppConfig config;
	config.window.width = plan.workload.width;
	config.window.height = plan.workload.height;
	config.window.resizable = false;
	config.window.title = "FlowUi benchmark";
	config.prefer_baked_capacities = false;
	config.dev.enabled = false;
	config.dev.monitoring.timing.cpuLevel =
		static_cast<devSystems::CpuTimingLevel>(FLOWUI_CONFIG_DEV_TIMING_LEVEL);
	// Balanced normally keeps children of short element invocations but only
	// aggregates their parents. Exclusive attribution needs the entire tree.
	if (mode == "performance")
		config.dev.monitoring.timing.balancedElementRetentionThresholdNs = 0;
	config.renderer.enableValidation = plan.profile.validation;
	config.renderer.enableDebugUtils = plan.profile.debugUtilities;
	config.renderer.framesInFlight = plan.profile.frameSlots;
	config.renderer.presentMode = PresentMode::Immediate;
	auto& workflow = config.agentic_workflow;
	workflow.enabled = true;
	workflow.application_id = "flowui.benchmark";
	workflow.application_revision = source;
	workflow.run_id = runId;
	workflow.local_attachment_enabled = true;
	workflow.visual_capture_enabled = mode == "visual";
	workflow.store_path = std::filesystem::absolute(".flowui/agentic/v1");
	workflow.provenance.set("application_build_profile",
							Json::make_object({{"compiler", compiler},
											   {"commands_sha256", commands},
											   {"profile", plan.profile.name}}));
	const auto started = std::chrono::steady_clock::now();
	std::uint64_t tick{}, lastFrame{}, generation{}, warm{}, observed{};
	bool pending = false, verified = false, cleaned = false;
	std::uint32_t index{};
	WindowId mainWindow = InvalidWindowId;
	const auto setup = [&](AppService& app) noexcept -> Status {
		try {
			mainWindow = app.mainWindowId();
			auto service = devSystems::agentic_workflow(app);
			if (!service)
				return unexpectedError(service.error());
			AgenticScenario scenario;
			scenario.descriptor.scenario_id = plan.workload.id;
			scenario.descriptor.revision = std::to_string(plan.workload.revision);
			scenario.descriptor.digest = digest;
			scenario.descriptor.fixture_id = "level-" + std::to_string(level.load);
			scenario.descriptor.seed = plan.seed;
			scenario.descriptor.deadline_ns = level.deadlineNs;
			using Progress = AgenticScenarioProgress;
			scenario.setup = [&](const AgenticScenarioContext& context) -> Result<Progress> {
				if (context.seed != plan.seed || context.cancellation_requested)
					return unexpectedError(invalid().error());
				if (observed < 2)
					return Progress::pending;
				warm = observed;
				return Progress::complete;
			};
			scenario.step = [&](const AgenticScenarioContext& context) -> Result<Progress> {
				if (pending || actions.size() >= level.intervals || tick >= context.app_tick)
					return unexpectedError(invalid().error());
				tick = context.app_tick;
				index = static_cast<std::uint32_t>(actions.size());
				pending = true;
				return Progress::pending;
			};
			scenario.verify = [&](const AgenticScenarioContext& context) -> Result<Progress> {
				verified = !pending && actions.size() == level.intervals &&
						   !context.cancellation_requested;
				AgenticScenarioAction assertion;
				assertion.name = "verified_presentations";
				assertion.target = plan.workload.id;
				assertion.state_revision = actions.size();
				assertion.assertion = true;
				assertion.passed = verified;
				if (auto status = context.record_action(assertion); !status)
					return unexpectedError(status.error());
				return verified ? Progress::complete : Progress::pending;
			};
			scenario.cleanup = [&](const AgenticScenarioContext&) -> Result<Progress> {
				index = 0;
				pending = false;
				cleaned = true;
				return Progress::complete;
			};
			if (auto status = service->get().register_scenario(std::move(scenario)); !status)
				return status;
			std::ofstream ready("window.tmp");
			ready << mainWindow << '\n';
			ready.close();
			if (!ready)
				return invalid();
			std::filesystem::rename("window.tmp", "window.txt");
			return Access::setFrameObservers(
				app,
				[&](AppService&, WindowId window) noexcept -> Status {
					return window == mainWindow ? workload.observe() : invalid();
				},
				[&](AppService& current, WindowId window) noexcept -> Status {
					auto& runtime = Access::runtime(current);
					const auto* record = Access::record(runtime, window);
					if (!record || window != mainWindow || record->pendingPresentationCount ||
						record->acceptedVisibleFrames != record->presentedVisibleFrames ||
						record->presentedVisibleFrames != observed + 1 ||
						(lastFrame && lastFrame + 1 != record->frameNumber))
						return invalid();
					auto& renderer = Access::renderer(runtime);
					const auto target = renderer.targetSnapshot(record->graphics);
					if (!observed)
						generation = target.targetGeneration;
					if (target.activeExtent !=
							PixelExtent{plan.workload.width, plan.workload.height} ||
						target.targetGeneration != generation ||
						target.framesInFlight != plan.profile.frameSlots ||
						renderer.presentationMode(record->graphics) != PresentMode::Immediate)
						return invalid();
					lastFrame = record->frameNumber;
					++observed;
					if constexpr (requires { workload.afterDraw(current); }) {
						if (!workload.producerComplete())
							return invalid();
						if (auto status = workload.afterDraw(current); !status)
							return status;
					}
					if (pending) {
						const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
												 std::chrono::steady_clock::now() - started)
												 .count();
						actions.emplace_back(tick, lastFrame, record->lastSubmissionSerial,
											 workload.expectedDigest(),
											 static_cast<std::uint64_t>(elapsed),
											 workload.constructed());
						pending = false;
					}
					if constexpr (requires { workload.inject(current, index, false); }) {
						// Input is consumed on the next poll. Match the warmup loop below,
						// then follow the measured action sequence through button release.
						if (actions.size() == level.intervals) {
							workload.finishInput();
							return {};
						}
						const auto nextAction =
							tick   ? static_cast<std::uint32_t>(actions.size())
							: warm ? static_cast<std::uint32_t>((observed - warm) %
																std::max(1u, level.warmupFrames))
								   : 0u;
						return workload.inject(current, nextAction,
											   actions.size() + 1 == level.intervals);
					}
					return {};
				});
		} catch (...) {
			return unexpectedError(FlowUi::detail::currentExceptionError(ErrorSite::AppInitialize));
		}
	};
	auto build = [&](AppService& app, UiManager& ui) noexcept -> Status {
		std::error_code error;
		if ((cleaned && std::filesystem::exists("retire", error)) ||
			std::chrono::steady_clock::now() - started > std::chrono::nanoseconds(level.deadlineNs))
			return app.requestStop();
		if (!pending && !tick && warm)
			index =
				static_cast<std::uint32_t>((observed - warm) % std::max(1u, level.warmupFrames));
		if constexpr (requires { workload.beforeBuild(app, index); }) {
			if (auto status = workload.beforeBuild(app, index); !status)
				return status;
		}
		return workload.build(ui, index);
	};
	auto result = FlowUi::run(config, build, setup);
	workload.retire();
	const auto* completed = std::get_if<RunCompleted>(&result);
	if (!completed || !completed->terminalStatus || !verified || !cleaned ||
		actions.size() != level.intervals) {
		std::cerr << "Replay did not retire cleanly (" << actions.size() << " actions)\n";
		return 4;
	}
	std::ofstream stream("actions.tmp");
	stream << "actionIndex,appTick,windowId,windowFrame,submissionSerial,digest,timeNs,"
			  "completedUnits\n";
	for (std::size_t action = 0; action < actions.size(); ++action) {
		const auto& item = actions[action];
		stream << action << ',' << item.tick << ',' << mainWindow << ',' << item.frame << ','
			   << item.serial << ',' << item.digest << ',' << item.timestamp << ',' << item.count
			   << '\n';
	}
	stream.close();
	if (!stream)
		return 4;
	std::filesystem::rename("actions.tmp", "actions.csv");
	return 0;
}
} // namespace bench::AgenticReplay
