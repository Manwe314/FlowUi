#include "../../cases/runtime/PublicFixture.hpp"
#include "FlowUi/Public/Core/BootStrap/Flow.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"
#if FLOWUI_CONFIG_RENDERER_VULKAN
#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"
#endif
#if FLOWUI_CONFIG_BROWSER
#include <emscripten.h>
#endif

#include <memory>

namespace {
using namespace FlowUi;
using namespace FlowUi::test::runtime;

#if FLOWUI_CONFIG_BROWSER
// The red child overflows its clipped parent. Its two backgrounds disambiguate
// an incorrect opacity from a change to the foreground color.
void buildBlendSamples() {
	for (unsigned sample = 0; sample < 2; ++sample) {
		Clay_ElementDeclaration background{};
		background.layout.sizing = {CLAY_SIZING_FIXED(40), CLAY_SIZING_FIXED(32)};
		background.floating.attachTo = CLAY_ATTACH_TO_ROOT;
		background.floating.offset = {160.f + 64.f * sample, 20.f};
		background.floating.zIndex = 5;
		background.backgroundColor = sample ? Clay_Color{255, 255, 255, 255}
											: Clay_Color{0, 0, 0, 255};
		background.clip = {.horizontal = true, .vertical = true};
		CLAY(CLAY_IDI("blend sample", sample), background) {
			Clay_ElementDeclaration overlay{};
			overlay.layout.sizing = {CLAY_SIZING_FIXED(56), CLAY_SIZING_FIXED(32)};
			overlay.backgroundColor = {255, 0, 0, 128};
			CLAY(CLAY_IDI("translucent red", sample), overlay) {}
		}
	}
}
#endif

struct MoveOnlyBuilder {
	std::unique_ptr<unsigned> count;
	void operator()(AppService& app, UiManager& ui) {
		buildFixture(app, ui);
		FLOWUI_RUNTIME_CHECK(++*count > 0);
	}
};

static_assert(requires(AppConfig config) {
	{ config.platform } -> std::same_as<PlatformOptions&>;
	{ config.execution } -> std::same_as<ExecutionOptions&>;
	{ run(config, MoveOnlyBuilder{}) } noexcept -> std::same_as<RunResult>;
});
#if FLOWUI_CONFIG_RENDERER_VULKAN
static_assert(requires(AppConfig config, vulkan::Options options) {
	{ vulkan::run(config, options, MoveOnlyBuilder{}) } noexcept -> std::same_as<RunResult>;
});
#endif
} // namespace

int main() {
	FLOWUI_RUNTIME_CHECK(rendererBuildInformation().contractRevision == 6u);
	AppConfig config;
	config.resources.use_build_directory = false;
	config.window.width = 200;
	config.window.height = 140;
	config.renderer.enableValidation = false;
	const auto font = locate_resource("fonts/Inter.arfont", config.resources);
	FLOWUI_RUNTIME_CHECK(font && read_file_bytes(*font));
#if FLOWUI_CONFIG_RENDERER_VULKAN
	const auto shader = locate_resource("shaders/flowui_ui_solid.vert.spv", config.resources);
	FLOWUI_RUNTIME_CHECK(shader && read_file_bytes(*shader));

	vulkan::Options options;
	options.enableValidation = false;
	options.enableDebugUtils = false;
#endif
	static unsigned mainBuilderCalls = 0, setupCalls = 0, secondaryCalls = 0;
	static WindowId reserved = InvalidWindowId;
	static bool multipleWindows = false;
	auto build = [builder = MoveOnlyBuilder{std::make_unique<unsigned>()}](
					 AppService& app, UiManager& ui) mutable -> Status {
		builder(app, ui);
		++mainBuilderCalls;
#if FLOWUI_CONFIG_BROWSER
		buildBlendSamples();
		const auto& frame = ui.getCurrentFrameInput();
		const auto size = Clay_GetLayoutDimensions();
		// Read the real frame input. Keep the observations alive across page resizes.
		EM_ASM({
			const probe = Module['testFrame'] || ({text: "", presses: 0});
			probe.width = $0;
			probe.height = $1;
			probe.sequence = $2;
			probe.focused = !!$3;
			if ($4 && !probe.down) ++probe.presses;
			probe.down = !!$4;
			Module['testFrame'] = probe;
		}, size.width, size.height, mainBuilderCalls, int(frame.windowFocused), int(frame.mouseDown[0]));
		for (const auto scalar : frame.text)
			EM_ASM({ Module['testFrame'].text += String.fromCodePoint($0); }, static_cast<unsigned>(scalar));
		// The driver explicitly requests stop after inspecting presented pixels.
		if (mainBuilderCalls > 1800)
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppInitialize));
#else
		if (mainBuilderCalls >= 2 && (!multipleWindows || secondaryCalls > 0))
			return app.requestStop();
		FLOWUI_RUNTIME_CHECK(mainBuilderCalls < 120);
#endif
		return {};
	};
	const auto setup = [](AppService& app) {
		++setupCalls;
		multipleWindows = app.supportsMultipleWindows();
#if FLOWUI_CONFIG_RENDERER_VULKAN
		FLOWUI_RUNTIME_CHECK(multipleWindows);
#endif
		if (!multipleWindows)
			return;
		const auto requested = app.requestWindow(
			WindowConfigOverrides{.title = "Installed runtime secondary"}, ServiceResourceElement{},
			[&app](ElementBuilder<ServiceResourceElement>&, WindowId window) {
				FLOWUI_RUNTIME_CHECK(app.hasWindow(reserved) && window == reserved);
				++secondaryCalls;
			});
		FLOWUI_RUNTIME_CHECK(requested && !app.hasWindow(*requested));
		reserved = *requested;
	};
#if FLOWUI_CONFIG_RENDERER_VULKAN
	const auto outcome = vulkan::run(config, options, std::move(build), setup);
#else
	const auto outcome = run(config, std::move(build), setup);
#endif
	if (std::holds_alternative<RunAccepted>(outcome)) {
		FLOWUI_RUNTIME_CHECK(setupCalls == 0 && mainBuilderCalls == 0 && secondaryCalls == 0);
		return EXIT_SUCCESS;
	}
	const auto status = completed(outcome);
	if (!status) {
		const auto message = status.error().message();
		std::fprintf(stderr, "Installed runtime: %.*s\n", static_cast<int>(message.size()),
					 message.data());
	}
	FLOWUI_RUNTIME_CHECK(status && setupCalls == 1 && mainBuilderCalls >= 2 &&
						 (multipleWindows ? secondaryCalls >= 1 : secondaryCalls == 0));
	FlowUi::test::checkpoint("installed");
    return FlowUi::test::finish();
}
