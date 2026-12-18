#include "FlowUi/Private/Contracts/application/BootstrapContract.hpp"
#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "Profiles/Operation.hpp"
#include "Workloads/Interactions.hpp"
#include "Workloads/Tiles.hpp"
#if !BENCH_RECORDING
#include <GLFW/glfw3.h>
#endif
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <ctime>
#include <iostream>
#include <mutex>
#include <string_view>
#include <thread>
#include <vector>

namespace {
using namespace FlowUi;
using Access = FlowUi::detail::RuntimeTestAccess;
using Tick = std::uint64_t;
[[nodiscard]] Tick now() noexcept {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(
			   std::chrono::steady_clock::now().time_since_epoch())
		.count();
}
struct Frame {
	Tick time, frame, serial;
	unsigned alias, action;
};
struct Transition {
	Tick requested{}, drawn{}, close{}, retired{};
};
struct Window {
	WindowId id = InvalidWindowId;
	unsigned built{}, drawn{};
};
/** Track every window independently. The last window to complete an action releases the barrier. */
struct Trial {
	bench::Tiles tiles;
	bench::InteractionCycle gesture;
	[[nodiscard]] bool interacting() const noexcept { return name.starts_with("interaction."); }
	std::array<Window, 4> windows{};
	std::vector<Frame> samples;
	std::vector<Transition> cycles;
	std::jthread driver;
	std::atomic<Tick> wake{};
	bench::Profile profile{};
	std::string_view name;
	Tick started{}, ready{}, first{}, offered{}, response{}, stop{}, deadline{};
	std::clock_t cpuBegin{}, cpuEnd{};
	unsigned amount{}, windowCount = 1, action{}, warm{}, intervals{}, activations{}, idleFrames{};
	bool done = false, failed = false, requestClose = false, released = false;
	unsigned presses{};
	Tick mainGeneration{}, childGeneration{};
	enum class Restore { initial, resizing, minimizing, suspended, restoring, focused };
	Restore restore = Restore::initial;
	unsigned heldFrame{}, restoredFrame{};
	[[nodiscard]] Status restoreCycle(AppService& app, unsigned alias, PixelExtent extent,
									  Tick time) {
		using Route = FlowUi::AppWindow::InputRoute;
		auto* child = Access::record(Access::runtime(app), windows[1].id);
		if (!child || !windows[1].drawn)
			return {};
		const unsigned width = action % 2 ? 640 : 660;
		if (restore != Restore::initial && time - cycles.back().requested > 5'000'000'000ULL) {
			std::cerr << "Window manager did not complete transition "
					  << static_cast<unsigned>(restore) << " (input route "
					  << static_cast<unsigned>(child->inputRoute) << ")\n";
			return failure(app);
		}
#if !BENCH_RECORDING
		const auto handle = Access::nativeWindow(app, windows[1].id);
		if (!handle)
			return unexpectedError(handle.error());
		auto* window = static_cast<GLFWwindow*>(*handle);
#endif
		if (restore == Restore::initial && alias == 0) {
			cycles.emplace_back(Transition{time});
			restore = Restore::resizing;
#if BENCH_RECORDING
			return child->platformState.resizeForTest({float(width), 420}, {width, 420}, {1, 1});
#else
			glfwFocusWindow(window);
			glfwSetWindowSize(window, static_cast<int>(width), 420);
#endif
		} else if (restore == Restore::resizing && alias == 1 &&
				   extent == PixelExtent{width, 420}) {
			cycles.back().drawn = time;
			restore = Restore::minimizing;
			return app.minimizeWindow(windows[1].id);
		} else if (restore == Restore::minimizing && alias == 0 &&
				   child->inputRoute == Route::Suspended) {
			heldFrame = windows[1].drawn;
			restore = Restore::suspended;
		} else if (restore == Restore::suspended && alias == 0) {
			if (windows[1].drawn != heldFrame)
				return failure(app);
			restore = Restore::restoring;
			cycles.back().close = time;
#if BENCH_RECORDING
			return child->platformState.restoreForTest();
#else
			glfwRestoreWindow(window);
			glfwShowWindow(window);
			glfwFocusWindow(window);
#endif
		} else if (restore == Restore::restoring && alias == 1 &&
				   child->inputRoute == Route::Active) {
			if (extent.width != width || child->frameInput.mouseDown[0])
				return failure(app);
			cycles.back().retired = time;
			restore = Restore::focused;
			restoredFrame = windows[0].drawn;
#if BENCH_RECORDING
			return Access::record(Access::runtime(app), windows[0].id)
				->platformState.restoreForTest();
#else
			const auto mainHandle = Access::nativeWindow(app, windows[0].id);
			if (!mainHandle)
				return unexpectedError(mainHandle.error());
			glfwFocusWindow(static_cast<GLFWwindow*>(*mainHandle));
#endif
		} else if (restore == Restore::focused && alias == 0 && windows[0].drawn > restoredFrame) {
			if (!Access::record(Access::runtime(app), windows[0].id)->inputState.focused())
				return {};
			if (++action == amount)
				return finish(app);
			restore = Restore::initial;
		}
		return {};
	}
	[[nodiscard]] bool lifecycle() const noexcept { return name.starts_with("lifecycle."); }
	[[nodiscard]] Status failure(AppService& app) noexcept {
		failed = true;
		return app.requestStop();
	}
	[[nodiscard]] Status finish(AppService& app) noexcept {
		const auto diagnostics = app.rendererDiagnostics();
		if (!diagnostics || diagnostics->lost || diagnostics->rejectedSubmissionCount ||
			diagnostics->quarantinedSubmissionCount || diagnostics->lostEventCount)
			return failure(app);
		stop = now();
		done = true;
		return app.requestStop();
	}
	[[nodiscard]] Status open(AppService& app, unsigned alias) {
		auto child = app.requestWindow(
			WindowConfigOverrides{.width = 640, .height = 420, .title = "FlowUi child"},
			[this, alias](AppService& service, UiManager& ui) {
				return build(service, ui, alias);
			});
		if (!child)
			return unexpectedError(child.error());
		windows[alias] = Window{*child};
		return {};
	}
	[[nodiscard]] Status advanceChurn(AppService& app) {
		if (!cycles.empty()) {
			auto& cycle = cycles.back();
			if (requestClose) {
				requestClose = false;
				cycle.close = now();
				return app.requestWindowClose(windows[1].id);
			}
			if (!cycle.close || app.hasWindow(windows[1].id))
				return {};
			cycle.retired = now();
			windows[1] = {};
			if (cycles.size() == amount)
				return finish(app);
		}
		cycles.emplace_back(Transition{now()});
		return open(app, 1);
	}
	[[nodiscard]] Status build(AppService& app, UiManager& ui, unsigned alias) {
		if (now() > deadline || done)
			return failure(app);
		auto& current = windows[alias];
		if (lifecycle()) {
			const auto target = amount ? CLAY_IDI("Bench.Tile", 0) : CLAY_IDI("block", 0);
			ui.setPointerPolicy(target, {});
			if (ui.getPreviousFramesInteraction().isReleased(target)) {
				if (!released || presses != 1 || ++activations != 1)
					return failure(app);
			}
			const auto* record = Access::record(Access::runtime(app), app.mainWindowId());
			if (!record)
				return failure(app);
			for (const auto& event : record->inputState.events()) {
				if (const auto* click = std::get_if<PointerButtonEvent>(&event);
					click && click->pressed) {
					if (click->device != 678 || ++presses != 1)
						return failure(app);
				}
			}
		}
		++current.built;
		if (interacting()) {
			if (!gesture.draw(ui, amount, action))
				return failure(app);
			activations = gesture.hits;
			return ui.frameStatus();
		}
		if (lifecycle() && amount)
			return tiles.build(ui, activations);
		const auto count = lifecycle() ? 1u : 128u;
		unsigned declared = 0;
		Clay_ElementDeclaration root{};
		root.layout.sizing = {CLAY_SIZING_FIXED(640), CLAY_SIZING_FIXED(420)};
		root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
		CLAY(CLAY_ID("Surface"), root) {
			Clay_ElementDeclaration line{};
			line.layout.sizing = {CLAY_SIZING_FIXED(640), CLAY_SIZING_FIXED(50)};
			Clay_ElementDeclaration cell{};
			cell.layout.sizing = {CLAY_SIZING_FIXED(40), CLAY_SIZING_FIXED(50)};
			for (unsigned row = 0; declared < count; ++row) {
				CLAY(CLAY_IDI("row", row), line) {
					for (unsigned column = 0; column < 16 && declared < count; ++column) {
						cell.backgroundColor = {
							float(100 + (lifecycle() ? activations : current.built) % 128),
							float(20 + alias * 50), float(50 + column * 10), 255};
						CLAY(CLAY_IDI("block", declared), cell) {
							++declared;
						}
					}
				}
			}
		}
		if (declared != count)
			return failure(app);
		return ui.frameStatus();
	}
	[[nodiscard]] Status layout(AppService& app) {
		if (interacting())
			return Clay_GetElementData(CLAY_ID("fieldB")).boundingBox.width == 320 ? Status{}
																				   : failure(app);
		if (lifecycle() && amount)
			return tiles.observe();
		const auto bounds =
			Clay_GetElementData(CLAY_IDI("block", lifecycle() ? 0 : 127)).boundingBox;
		if (bounds.width != 40 || bounds.height != 50 || bounds.x != (lifecycle() ? 0 : 600) ||
			bounds.y != (lifecycle() ? 0 : 350))
			return failure(app);
		return {};
	}
	[[nodiscard]] Status afterDraw(AppService& app, WindowId id) {
		const auto time = now();
		unsigned alias = 0;
		while (alias < windows.size() && windows[alias].id != id)
			++alias;
		if (alias == windows.size() || time > deadline)
			return failure(app);
		auto& window = windows[alias];
		auto& runtime = Access::runtime(app);
		auto* record = Access::record(runtime, id);
		if (!record || record->pendingPresentationCount ||
			record->acceptedVisibleFrames != record->presentedVisibleFrames ||
			record->presentedVisibleFrames != ++window.drawn || window.drawn != window.built)
			return failure(app);
		auto& renderer = Access::renderer(runtime);
		const auto target = renderer.targetSnapshot(record->graphics);
		const auto extent = target.activeExtent;
#if !BENCH_RECORDING
		if (!bench::matchesRenderer(profile, renderer.presentationMode(record->graphics),
									target.framesInFlight)) {
			std::cerr << "Unexpected renderer mode or frame slots in window " << alias << '\n';
			return failure(app);
		}
#endif
		if (name == "windows.restore") {
			if (alias == 0) {
				if (extent != PixelExtent{640, 420} || target.targetGeneration < mainGeneration) {
					std::cerr << "Invalid main window extent or generation\n";
					return failure(app);
				}
				mainGeneration = target.targetGeneration;
			} else if (alias == 1) {
				if (restore == Restore::resizing && extent.width == (action % 2 ? 640u : 660u) &&
					target.targetGeneration == childGeneration) {
					std::cerr << "Child generation unchanged after resize\n";
					return failure(app);
				}
				childGeneration = target.targetGeneration;
			}
			return restoreCycle(app, alias, extent, time);
		}
		if (extent != (lifecycle() ? PixelExtent{1280, 840} : PixelExtent{640, 420}))
			return failure(app);
		if (lifecycle()) {
			if (!first) {
				first = time;
				cpuBegin = std::clock();
#if !BENCH_RECORDING
				if (name == "lifecycle.idle") {
					driver = std::jthread([this](std::stop_token stopToken) {
						std::mutex mutex;
						std::unique_lock lock(mutex);
						std::condition_variable_any timer;
						timer.wait_for(lock, stopToken, std::chrono::seconds(10),
									   [] { return false; });
						if (!stopToken.stop_requested()) {
							wake.store(now());
							glfwPostEmptyEvent();
						}
					});
				}
#endif
			}
			if (activations) {
				response = time;
				cpuEnd = std::clock();
				return finish(app);
			}
			if (!offered)
				++idleFrames;
			auto& sink = record->inputState.sink();
			if (!offered && (name == "lifecycle.start" || wake.load())) {
				offered = name == "lifecycle.start" ? now() : wake.load();
				if (!sink.pointerMove({.device = 678,
									   .target = id,
									   .kind = PointerKind::Virtual,
									   .x = amount ? 65.0f : 20.0f,
									   .y = 37}) ||
					!sink.pointerButton({.device = 678,
										 .target = id,
										 .kind = PointerKind::Virtual,
										 .pressed = true,
										 .phase = InputPhase::Begin}))
					return failure(app);
			} else if (offered && !released) {
				released = true;
				if (!sink.pointerButton({.device = 678,
										 .target = id,
										 .kind = PointerKind::Virtual,
										 .pressed = false,
										 .phase = InputPhase::End}))
					return failure(app);
			}
			return {};
		}
		if (name == "windows.churn") {
			if (alias == 0)
				return advanceChurn(app);
			if (!cycles.back().drawn) {
				cycles.back().drawn = time;
				requestClose = true;
			}
			return {};
		}
		if (action >= warm) {
			if (samples.size() == samples.capacity())
				return failure(app);
			samples.emplace_back(Frame{time, record->frameNumber, record->lastSubmissionSerial,
									   alias, action - warm});
		}
		for (unsigned index = 0; index < windowCount; ++index)
			if (windows[index].drawn <= action)
				return {};
		if (action == warm + intervals)
			return finish(app);
		++action;
		if (interacting() && !gesture.offer(record->inputState.sink(), id, action))
			return failure(app);
		return {};
	}
	[[nodiscard]] Status setup(AppService& app) {
		ready = now();
		windows[0].id = app.mainWindowId();
		for (unsigned index = 1; index < windowCount; ++index)
			if (auto status = open(app, index); !status)
				return status;
		std::cout << "ready\n" << std::flush;
		return Access::setFrameObservers(
			app, [this](AppService& service, WindowId) { return layout(service); },
			[this](AppService& service, WindowId id) { return afterDraw(service, id); });
	}
	[[nodiscard]] bool run() {
		AppConfig config;
		config.window.width = lifecycle() ? 1280 : 640;
		config.window.height = lifecycle() ? 840 : 420;
		config.window.highDPI = false;
		bench::applyRenderer(config, profile);
		config.prefer_baked_capacities = false;
		if (name == "windows.concurrent")
			windowCount = amount;
		if (name == "windows.restore")
			windowCount = 2;
		if (lifecycle() && amount && (!tiles.prepare(17) || !tiles.enterLevel(amount)))
			return false;
		cycles.reserve(100);
		samples.reserve((intervals + 8) * windowCount);
		auto main = [this](AppService& app, UiManager& ui) { return build(app, ui, 0); };
		auto onReady = [this](AppService& app) { return setup(app); };
		started = now();
		deadline = started + 90'000'000'000ull;
#if BENCH_RECORDING
		using namespace FlowUi::detail;
		auto admission = reserveManagedLaunch();
		if (!admission)
			return false;
		OwnedLaunch launch{.admission = std::move(*admission),
						   .config = std::move(config),
						   .initialBuild = main,
						   .setup = onReady};
		auto prepared = prepare(std::move(launch));
		if (!prepared)
			return false;
		auto& owner = **prepared;
		if (!owner.bindOwnerThread())
			return false;
		for (unsigned turn = 0; turn < 512; ++turn) {
			auto progress = owner.advance(ready && !done && !failed ? FrameOpportunity::Available
																	: FrameOpportunity::None);
			if (auto* status = std::get_if<Status>(&progress))
				return done && !failed && bool(*status);
			if (Access::hasState(owner))
				Access::renderer(owner).advanceCompletions();
		}
		return false;
#else
		auto outcome = FlowUi::run(config, main, onReady);
		auto* completed = std::get_if<RunCompleted>(&outcome);
		return done && !failed && completed && completed->terminalStatus;
#endif
	}
	void publish() const {
		std::cout << R"({"schemaVersion":1,"retired":true,"load":)" << amount << R"(,"readyNs":)"
				  << ready - started << R"(,"retirementNs":)" << now() - stop << R"(,"frames":)"
				  << idleFrames << R"(,"activations":)" << activations << R"(,"firstNs":)"
				  << (first ? first - started : 0) << R"(,"idleNs":)" << offered - first
				  << R"(,"responseNs":)" << response - offered << R"(,"cpuSeconds":)"
				  << double(cpuEnd - cpuBegin) / CLOCKS_PER_SEC << R"(,"cycles":[)";
		for (const auto& cycle : cycles) {
			if (&cycle != cycles.data())
				std::cout << ',';
			std::cout << '[' << cycle.requested << ',' << cycle.drawn << ',' << cycle.close << ','
					  << cycle.retired << ']';
		}
		std::cout << R"(],"samples":[)";
		for (const auto& frame : samples) {
			if (&frame != samples.data())
				std::cout << ',';
			std::cout << '[' << frame.alias << ',' << frame.action << ',' << frame.time << ','
					  << frame.frame << ',' << frame.serial << ']';
		}
		std::cout << "]}\n";
	}
};
[[nodiscard]] bool parse(std::string_view value, unsigned& result) {
	const auto parsed = std::from_chars(value.data(), value.data() + value.size(), result);
	return parsed.ec == std::errc{} && parsed.ptr == value.data() + value.size();
}
} // namespace

int main(int argc, char** argv) try {
	Trial trial;
	if ((argc != 5 && argc != 6) || !parse(argv[2], trial.amount))
		return 2;
	trial.name = argv[1];
	const auto profile = bench::operationProfile(argv[3]);
	if (!profile)
		return 2;
	trial.profile = *profile;
	if (trial.name == "interaction.popup" || trial.name == "interaction.shortcuts") {
		if (!trial.amount || trial.amount > 128 || (trial.amount & (trial.amount - 1)))
			return 2;
		trial.gesture.popup = trial.name == "interaction.popup";
	} else if (trial.name == "windows.concurrent") {
		if (!trial.amount || trial.amount > 4)
			return 2;
	} else if (trial.name == "windows.restore") {
		if (!trial.amount || trial.amount > 16)
			return 2;
	} else if (trial.name == "windows.churn") {
		if (!trial.amount || trial.amount > 100)
			return 2;
	} else if ((trial.name != "lifecycle.start" &&
				(BENCH_RECORDING || trial.name != "lifecycle.idle")) ||
			   trial.amount > 4096)
		return 2;
	const bool quick = std::string_view(argv[4]) == "smoke";
	if (!quick && std::string_view(argv[4]) != "standard")
		return 2;
	if (argc == 6) {
		if (trial.name != "lifecycle.start" || std::string_view(argv[5]) != "reopen")
			return 2;
		Trial initial;
		initial.name = trial.name;
		initial.profile = trial.profile;
		initial.amount = trial.amount;
		if (!initial.run())
			return 4;
		std::cout << "retired\n" << std::flush;
	}
	trial.warm = quick ? 4 : BENCH_RECORDING ? 8 : 60;
	trial.intervals = quick ? 12 : BENCH_RECORDING ? 32 : 240;
	if (trial.gesture.popup) {
		trial.warm = quick || BENCH_RECORDING ? 8 : 64;
		trial.intervals = quick ? 16 : BENCH_RECORDING ? 32 : 240;
	}
	if (!trial.run()) {
		std::cerr << "incomplete operation, action " << trial.action << ", main draws "
				  << trial.windows[0].drawn << "\n";
		return 4;
	}
	trial.publish();
	return std::cout ? 0 : 4;
} catch (const std::exception& error) {
	std::cerr << error.what() << '\n';
	return 4;
}
