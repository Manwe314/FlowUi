#include "BrowserPilot.hpp"
#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include "Workloads/PixelExtent.hpp"
#include "Workloads/Scene.hpp"
#include "Workloads/Tiles.hpp"
#include "bench/Runner.hpp"
#include <algorithm>
#include <vector>

#include <array>
#include <chrono>
#include <emscripten/emscripten.h>
#include <memory>

namespace {
using namespace FlowUi;
using Access = FlowUi::detail::RuntimeTestAccess;
namespace pilot = bench::browserPilot;

struct BrowserCase {
	std::string_view id, variants;
	unsigned maximum;
	[[nodiscard]] bool accepts(std::string_view value) const noexcept {
		auto choices = variants;
		while (choices.find(',') != choices.npos) {
			const auto delimiter = choices.find(',');
			if (choices.substr(0, delimiter) == value)
				return true;
			choices.remove_prefix(delimiter + 1);
		}
		return choices == value;
	}
};
constexpr BrowserCase cases[] = {
#include "BenchScenes.inc"
};

// clang-format off
EM_JS(void, prepareCanvas, (unsigned first, unsigned second, unsigned intervals), {
	const canvas = document.getElementById('canvas');
	const selection = window.flowUiBenchPlan || {id:'layout.tiles', variant:"", levels:[first,second], warmup:4, intervals};
	canvas.style.width = (selection.width || 1280) + 'px';
	canvas.style.height = (selection.height || 840) + 'px';
    Module['flowUiBenchSelection'] = selection;
    Module['flowUiBenchSamples'] = [];
	Module['flowUiBenchCapabilities'] = {
		host: 'browser', profiles: ['browser'], intervals: selection.intervals,
		cases: [{id: selection.id, variant: selection.variant, revision: 1, schedule: 'fixed_frames', levels: selection.levels}]
	};
});

EM_JS(void, awaitRetirement, (), {
	let hiddenDuringRun = document.hidden;
    let lostFocus = !document.hasFocus();
    const blur = () => { lostFocus = true; };
    window.addEventListener('blur', blur);
    const canvas = document.getElementById('canvas');
    const gl = canvas.getContext('webgl2');
    const extension = gl?.getExtension('WEBGL_debug_renderer_info');
    const renderer = extension ? gl.getParameter(extension.UNMASKED_RENDERER_WEBGL) : null;
	const hidden = () => { if (document.hidden) hiddenDuringRun = true; };
	document.addEventListener('visibilitychange', hidden);
	const deadline = setTimeout(() => Module['flowUiStop']?.(), Math.max(90000, Module['flowUiBenchSelection'].levels.length * 330000));
	Module['flowUiBenchmark'] = Module['flowUiRetired'].then(retirement => {
		clearTimeout(deadline);
		document.removeEventListener('visibilitychange', hidden);
		const completed = _flowUiBenchmarkFinish();
		const levels = Module['flowUiBenchSamples'];
		delete Module['flowUiBenchSamples'];
		const status = completed && retirement.code === 0 && !hiddenDuringRun ? 'complete' : 'failed';
		const result = {status, metric: 'browser_post_draw', levels, retirement, hiddenDuringRun,
            lostFocus, renderer, width:canvas.width, height:canvas.height, dpr:window.devicePixelRatio};
		console.log('FlowUi benchmark', result);
		return result;
	});
});
// clang-format on

[[nodiscard]] std::uint64_t clockNs() noexcept {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(
			   std::chrono::steady_clock::now().time_since_epoch())
		.count();
}

// Keep selection strings and level references alive until asynchronous retirement.
struct BrowserRun {
	std::array<char, 64> name{}, variant{};
	std::vector<bench::Level> levels;
	std::vector<bench::Step> steps;
	std::vector<std::vector<std::uint64_t>> work;
	bench::Scene scene;
	bench::Tiles tiles;
	PixelExtent extent{1280, 840};
	bool useTiles = false;
	std::uint64_t began = 0;

	[[nodiscard]] bool prepare() {
		const int count = EM_ASM_INT(
			{
				const plan = Module['flowUiBenchSelection'];
				stringToUTF8(plan.id, $0, 64);
				stringToUTF8(plan.variant || "", $1, 64);
				return plan.levels.length;
			},
			name.data(), variant.data());
		const unsigned warmup = EM_ASM_INT({ return Module['flowUiBenchSelection'].warmup; });
		const unsigned intervals = EM_ASM_INT({ return Module['flowUiBenchSelection'].intervals; });
		if (count < 1 || count > 128 || warmup > 600 || !intervals || intervals > 1200)
			return false;
		const auto selected =
			std::ranges::find(cases, std::string_view(name.data()), &BrowserCase::id);
		if (selected == std::end(cases) || !selected->accepts(variant.data()))
			return false;
		levels.reserve(count);
		steps.reserve(count);
		work.resize(count);
		for (unsigned index = 0; index < static_cast<unsigned>(count); ++index) {
			const unsigned load =
				EM_ASM_INT({ return Module['flowUiBenchSelection'].levels[$0]; }, index);
			if (load > selected->maximum || (!load && selected->maximum))
				return false;
			levels.emplace_back(
				bench::Level{.phase = "ascending",
							 .deadlineNs = (31 + (warmup + intervals) / 5) * bench::secondNs,
							 .index = index,
							 .load = load,
							 .warmupFrames = warmup,
							 .intervals = intervals});
			steps.emplace_back(levels.back());
			work[index].reserve(intervals + 1);
		}
		useTiles = std::string_view(name.data()) == "layout.tiles";
		if (useTiles)
			return bool(tiles.prepare(pilot::seed));
		if (selected->id == "gpu.pixels") {
			if (count != 1)
				return false;
			const auto [width, height] = bench::pixelExtent(levels.front().load);
			if (!width)
				return false;
			extent = {width, height};
		}
		scene.bind(name.data(), variant.data());
		return bool(scene.prepare(pilot::seed));
	}
	std::uint64_t presented = 0;
	std::size_t current = 0;
	bool observedError = false;

	[[nodiscard]] Status enter() noexcept {
		steps[current].start(clockNs());
		return useTiles ? tiles.enterLevel(levels[current].load)
						: scene.enterLevel(levels[current].load);
	}

	[[nodiscard]] Status draw(AppService& app, WindowId window) noexcept {
		const auto time = clockNs();
		auto& step = steps[current];
		auto& runtime = Access::runtime(app);
		const auto* record = Access::record(runtime, window);
		if (!record || record->pendingPresentationCount ||
			record->acceptedVisibleFrames != record->presentedVisibleFrames ||
			record->presentedVisibleFrames != presented + 1 ||
			Access::renderer(runtime).targetExtent(record->graphics) != extent) {
			step.fail("invalid_work", "unexpected_canvas_or_frame");
			return app.requestStop();
		}
		presented = record->presentedVisibleFrames;
		if (!useTiles) {
			if (auto checked = scene.afterDraw(app); !checked)
				return checked;
			if (!scene.producerComplete()) {
				step.fail("missing_evidence", "missing_producer");
				return app.requestStop();
			}
		}
		if (step.phase() == bench::Phase::mark || step.phase() == bench::Phase::sample)
			work[current].emplace_back(time - began);
		if (!step.present({time, record->frameNumber, record->lastSubmissionSerial, presented,
						   step.action(), useTiles ? tiles.constructed() : scene.constructed()}))
			return app.requestStop();
		if (step.phase() != bench::Phase::finished) {
			if (!useTiles)
				return scene.inject(app, step.action(), step.action() == step.level().intervals);
			return {};
		}
		if (++current == steps.size())
			return app.requestStop();
		return enter();
	}

	[[nodiscard]] Status setup(AppService& app) noexcept try {
		if (auto started = enter(); !started)
			return started;
		return Access::setFrameObservers(
			app,
			[this](AppService& service, WindowId window) noexcept -> Status {
				if (window != service.mainWindowId() || !steps[current].layout())
					return service.requestStop();
				return useTiles ? tiles.observe() : scene.observe();
			},
			[this](AppService& service, WindowId window) noexcept {
				return draw(service, window);
			});
	} catch (...) {
		return unexpectedError(FlowUi::detail::currentExceptionError(ErrorSite::AppInitialize));
	}
};

std::unique_ptr<BrowserRun> runState;
} // namespace

/** Called by the page after the browser driver releases the runtime.
 * Copy the short smoke stream to JS outside all measured intervals. */
extern "C" EMSCRIPTEN_KEEPALIVE int flowUiBenchmarkFinish() noexcept {
	if (!runState || EM_ASM_INT({ return !!Module['flowUiDriver']; }))
		return 0;
	auto finished = std::move(runState);
	for (std::size_t index = 0; index < finished->steps.size(); ++index) {
		const auto& step = finished->steps[index];
		// clang-format off
		EM_ASM({
			Module['flowUiBenchSamples'].push({
				load: $0, status: UTF8ToString($1, $2), reason: $4 ? UTF8ToString($3, $4) : "",
				stamps: []
			});
		}, step.level().load, step.status().data(), step.status().size(),
		   step.reason().data(), step.reason().size());
		for (const auto& stamp : step.recorder().stamps()) {
			EM_ASM({
				const levels = Module['flowUiBenchSamples'];
				levels[levels.length - 1].stamps.push({
					timeNs: $0, windowFrame: $1, submissionSerial: $2,
					presentedCount: $3, actionIndex: $4, completedUnits: $5, buildToDrawNs: $6
				});
			}, static_cast<double>(stamp.timeNs), static_cast<double>(stamp.windowFrame),
			   static_cast<double>(stamp.submissionSerial), static_cast<double>(stamp.presentedCount),
			   stamp.actionIndex, stamp.completedUnits, static_cast<double>(finished->work[index][stamp.actionIndex]));
		}
		// clang-format on
	}
	if (finished->useTiles)
		finished->tiles.retire();
	else
		finished->scene.retire();
	return finished->current == finished->steps.size() && !finished->observedError;
}

int main() {
	prepareCanvas(pilot::loads[0], pilot::loads[1], pilot::intervals);
	runState = std::make_unique<BrowserRun>();
	if (!runState->prepare())
		return 1;
	AppConfig config;
	config.window.width = runState->extent.width;
	config.window.height = runState->extent.height;
	config.window.highDPI = false;
	config.renderer.enableValidation = false;
	config.renderer.enableDebugUtils = false;
	config.prefer_baked_capacities = false;
	config.errors.observer.mode = ErrorReportingMode::SinkAndDefault;
	config.errors.observer.sink = {runState.get(),
								   [](void* owner, const ErrorEventView& event) noexcept {
									   if (event.error)
										   static_cast<BrowserRun*>(owner)->observedError = true;
								   }};
	const auto outcome = FlowUi::run(
		config,
		[](AppService& app, UiManager& ui) noexcept -> Status {
			auto& step = runState->steps[runState->current];
			runState->began = clockNs();
			if (!step.begin(runState->began))
				return app.requestStop();
			if (runState->useTiles)
				return runState->tiles.build(ui, step.action());
			if (auto checked = runState->scene.beforeBuild(app, step.action()); !checked)
				return checked;
			return runState->scene.build(ui, step.action());
		},
		[](AppService& app) noexcept { return runState->setup(app); });
	if (!std::holds_alternative<RunAccepted>(outcome)) {
		runState.reset();
		return 1;
	}
	awaitRetirement();
	return 0;
}
