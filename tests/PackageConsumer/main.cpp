#include "FlowUi.hpp"
#include "FlowUi/Public/Core/resources/Resources.hpp"
#include "FlowUi/Public/Core/errorManagement/Exception.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#include <array>
#include <iostream>
#include <utility>

namespace {
template <typename Value>
[[nodiscard]] Value checked(FlowUi::Result<Value> result) {
	if (!result)
		throw FlowUi::FlowUiException(result.error());
	return std::move(*result);
}

struct CanvasPayload {
	float horizontal = 0;
};

/** Prove installed public typed viewport authoring through a real Vulkan App frame. */
[[nodiscard]] bool runTypedViewport(FlowUi::App& application) {
	using namespace FlowUi;
	auto& viewports = checked(application.viewPorts()).get();
	uint32_t prepared = 0;
	float observed = 0;
	auto render = [&](ViewportContext& context, const CanvasPayload& payload) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		if (context.surfaceExtent() != PixelExtent{80, 48} || context.camera().scaleX != 2 ||
			context.occurrences().size() != 2)
			return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		++prepared;
		observed = payload.horizontal;
		return std::array<ViewportPrimitive, 1>{ViewportSolid{
			.placement = {.bounds = {payload.horizontal, -5, 10, 10}},
			.fillRgba8 = 0xffc08040u}};
	};
	const auto canvas = checked(viewports.registerCommon(CommonViewportDefinition<CanvasPayload, decltype(render)>{
		.settings = {.camera = {.zoom = 2}, .fixedPixelExtent = {80, 48},
			.sizingPolicy = ViewportSizingPolicy::FixedPixels},
		.key = "package/canvas", .render = std::move(render)}));
	for (uint32_t frame = 0; frame < 4; ++frame) {
		if (!application.pollEvents() || !application.beginFrame())
			return false;
		auto& ui = checked(application.ui()).get();
		const auto mirror = CLAY_ID("package canvas mirror");
		const auto home = CLAY_ID("package canvas home");
		Clay_ElementDeclaration image{};
		image.layout.sizing = {.width = CLAY_SIZING_FIXED(100), .height = CLAY_SIZING_FIXED(60)};
		image.image.imageData = checked(ui.imageData(canvas, mirror));
		CLAY(mirror, image) {}
		const auto horizontal = static_cast<float>(frame);
		image.image.imageData = checked(ui.imageData(canvas, CanvasPayload{.horizontal = horizontal}, home));
		CLAY(home, image) {}
		if (prepared != frame || !application.endFrame() || prepared != frame + 1 ||
			observed != horizontal || !application.drawFrame())
			return false;
	}
	return viewports.remove(canvas).has_value();
}
} // namespace

#if defined(_MSC_VER)
#include <crtdbg.h>
#include <cstdlib>
#endif

int main(int argument_count, char**) {
#if defined(_MSC_VER)
	_CrtSetReportMode(_CRT_ASSERT, _CRTDBG_MODE_FILE);
	_CrtSetReportFile(_CRT_ASSERT, _CRTDBG_FILE_STDERR);
	_set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#endif
	FlowUi::ResourceConfig config;
	config.use_build_directory = false;
	const auto font = FlowUi::locate_resource("fonts/Inter.arfont", config);
	const auto shader = FlowUi::locate_resource("shaders/flowui_ui_solid.vert.spv", config);
	if (!font || !shader || !FlowUi::read_file_bytes(*font))
		return 1;
	// Exercise both function imports and Clay's public data import.
	FlowUi::App application;
	if (argument_count > 1) {
		FlowUi::AppConfig app_config;
		app_config.resources = config;
		if (argument_count > 2) {
			const auto runtime_font = FlowUi::locate_resource("fonts/runtime.ttf", config);
			if (!runtime_font) return 3;
			app_config.ui.defaultFontFamily.faces.front().path = *runtime_font;
		}
		app_config.window.width = 320;
		app_config.window.height = 240;
		app_config.renderer.enableValidation = true;
		app_config.errors.policy.defaultFont = FlowUi::DefaultFontFailurePolicy::FailAppImmediately;
		application = checked(FlowUi::makeApplication(app_config));
		if (!runTypedViewport(application))
			return 2;
	}
	const auto layout = CLAY_LAYOUT_DEFAULT;
	std::cout << checked(FlowUi::path_to_utf8(*font)) << '\n';
	return layout.childGap == 0u && Clay_MinMemorySize() > 0u ? 0 : 1;
}
