#include "FlowUi.hpp"
#include "FlowUi/Public/Core/managers/FontManager.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#include <algorithm>
#include <array>
#include <chrono>
#include <string>
#include <type_traits>

#if defined(FLOWUI_CONSUMER_EXPECT_RECORDING_RENDERER) && \
	FLOWUI_CONSUMER_EXPECT_RECORDING_RENDERER &&          \
	(FLOWUI_RENDERER_VULKAN || FLOWUI_VIEWPORT_INTEROP)
#error The installed consumer selected an unexpected graphics provider.
#endif
#if defined(VK_VERSION_1_0) || defined(GLFW_VERSION_MAJOR)
#error The installed consumer must remain independent of native SDK declarations.
#endif

int main() {
	using namespace FlowUi;
    constexpr ResourceKey sourceName{"installed.source"};
	static_assert(sourceName.value == ResourceKey::fromName("installed.source").value);
	static_assert(sourceName.inWindow(7).withDomain(ResourceDomain::Viewport).value ==
				  sourceName.value);
	static_assert(std::is_trivially_copyable_v<ResourceKey>);
	static_assert(ResourceKeyFormatVersion == 1);
	AppConfig config;
	config.window.width = 320;
	config.window.height = 200;
	config.resources.use_build_directory = false;
	config.resources.use_platform_defaults = false;
	config.resources.roots.emplace_back(FLOWUI_RECORDING_RESOURCE_PACK);
	auto result = makeApplication(config);
	if (!result)
		return 1;
	auto app = std::move(*result);
	auto fonts = app.fonts();
	if (!fonts || !fonts->get().getFontById(0))
		return 2;
	auto viewports = app.viewPorts();
	if (!viewports)
		return 3;
	const auto catalogue = fonts->get().glyphCatalogue(0);
	if (!catalogue)
		return 6;
	std::array<PositionedGlyph, 2> placements{};
	constexpr std::array<uint32_t, 2> codepoints{'F', 'U'};
	for (size_t placement = 0; placement < placements.size(); ++placement) {
		const auto found = std::find_if(catalogue->begin(), catalogue->end(),
										[codepoint = codepoints[placement]](const auto& glyph) {
											return glyph.metrics.codepoint == codepoint;
										});
		if (found == catalogue->end() || found->emSize <= 0)
			return 7;
		const float scale = 18 / found->emSize;
		placements[placement] = {
			.glyph = found->reference,
			.bounds = {12 + static_cast<float>(placement) * 32 + found->metrics.planeLeft * scale,
					   44 - found->metrics.planeTop * scale,
					   (found->metrics.planeRight - found->metrics.planeLeft) * scale,
					   (found->metrics.planeTop - found->metrics.planeBottom) * scale}};
	}
	uint32_t preparedSourceCount = 0;
	uint32_t preparedCanvasCount = 0;
	const auto sourceCreated = viewports->get().create(
		ResourceKey::fromName(std::string{"installed.source"}),
		{.logicalExtent = {64, 48},
		 .pixelExtent = {64, 48},
		 .sizingPolicy = ViewportSizingPolicy::FixedPixels},
		[&preparedSourceCount](CommonViewportContext& context) noexcept -> Status {
			++preparedSourceCount;
			const std::array<ViewportCommand, 1> commands{
				ViewportRectangle{.bounds = {0, 0, 64, 48}, .colorRgba8 = 0xff804020u}};
			return context.draw(commands);
		});
	if (!sourceCreated)
		return 8;
	const auto source = viewports->get().getViewPort(sourceName);
	if (!source || !*source)
		return 9;
    if ((*source)->getKey().value != sourceName.value ||
		(*source)->getKey().domain != ResourceDomain::Viewport ||
		(*source)->getKey().window != app.mainWindowId())
		return 21;
	const auto producer = (*source)->imageSource();
	const std::array<ViewportImageSource, 1> inputs{producer};
	if (!viewports->get().create(
			"installed.canvas",
			{.view = {.worldToLogical = {.xx = 0.9f, .yy = 0.9f, .tx = 3, .ty = 2}},
			 .logicalExtent = {100, 60},
			 .inputs = {inputs}},
			[producer, placements,
			 &preparedCanvasCount](CommonViewportContext& context) noexcept -> Status {
				++preparedCanvasCount;
				const auto image = context.resources().useViewport(producer);
				if (!image)
					return unexpectedError(image.error());
				const auto glyphs = context.resources().useGlyphRun({.glyphs = placements});
				if (!glyphs)
					return unexpectedError(glyphs.error());
				const std::array<ViewportCommand, 3> commands{
					ViewportImage{.image = *image, .bounds = {0, 0, 46, 28}},
					ViewportImage{.image = *image, .bounds = {50, 0, 46, 28}}, *glyphs};
				return context.draw(commands);
			}))
		return 11;
	uint32_t acceptedFrames = 0;
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	while (acceptedFrames < 2 && std::chrono::steady_clock::now() < deadline) {
		// shouldClose progresses ordinary events, transfers, receipts and report delivery.
		const auto closed = app.shouldClose();
		if (!closed || *closed)
			return 12;
		const auto began = app.beginFrame();
		if (!began) {
			if (began.error().code == ErrorCode::FrameNotReady)
				continue;
			return 13;
		}
		auto ui = app.ui();
		if (!ui)
			return 14;
		Clay_ElementDeclaration image{};
		image.layout.sizing = {CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(60)};
		const auto texture = viewports->get().getTexture("installed.canvas");
		if (!texture)
			return 15;
		image.image.imageData = ui->get().imageData(*texture);
		CLAY(CLAY_ID("installed.canvas.output"), image) {}
		const auto ended = app.endFrame();
		if (!ended) {
			if (ended.error().code == ErrorCode::FrameNotReady)
				continue;
			return 16;
		}
		const auto beforeDraw = app.rendererDiagnostics();
		if (!beforeDraw)
			return 17;
		const auto drawn = app.drawFrame();
		if (!drawn) {
			if (drawn.error().code == ErrorCode::FrameNotReady)
				continue;
			return 17;
		}
		if (!app.pollEvents())
			return 18;
		const auto afterDraw = app.rendererDiagnostics();
		if (!afterDraw)
			return 19;
		if (afterDraw->acceptedSubmissionCount > beforeDraw->acceptedSubmissionCount)
			++acceptedFrames;
	}
	const auto diagnostics = app.rendererDiagnostics();
	return acceptedFrames == 2 && preparedSourceCount >= 2 &&
				   preparedSourceCount == preparedCanvasCount && diagnostics &&
				   !diagnostics->lost && diagnostics->acceptedSubmissionCount >= 2
			   ? 0
			   : 20;
}
