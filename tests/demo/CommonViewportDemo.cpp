#include "FlowUi/Public/Core/application/App.hpp"
#include "FlowUi/Public/Core/errorManagement/Exception.hpp"
#include "FlowUi/Public/Core/managers/FontManager.hpp"
#include "FlowUi/Public/Core/managers/IconManager.hpp"
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {
using namespace FlowUi;

template <typename Value>
[[nodiscard]] Value checked(Result<Value> result) {
	if (!result)
		throw FlowUiException(result.error());
	return std::move(*result);
}
void checked(Status status) {
	if (!status)
		throw FlowUiException(status.error());
}

[[nodiscard]] std::vector<PositionedGlyph> prepareLabel(FontManager& fonts) {
	const auto catalogue = checked(fonts.glyphCatalogue(0));
	constexpr std::string_view label = "FlowUi";
	std::vector<PositionedGlyph> placements;
	placements.reserve(label.size());
	float horizontal = 24;
	for (const auto character : label) {
		const auto found =
			std::find_if(catalogue.begin(), catalogue.end(), [character](const auto& glyph) {
				return glyph.metrics.codepoint ==
					   static_cast<uint32_t>(static_cast<unsigned char>(character));
			});
		if (found == catalogue.end() || found->emSize <= 0)
			throw FlowUiException(
				makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::ViewportConfigure));
		const float scale = 26 / found->emSize;
		placements.emplace_back(PositionedGlyph{
			.glyph = found->reference,
			.bounds = {horizontal + found->metrics.planeLeft * scale,
					   164 - found->metrics.planeTop * scale,
					   (found->metrics.planeRight - found->metrics.planeLeft) * scale,
					   (found->metrics.planeTop - found->metrics.planeBottom) * scale}});
		horizontal += found->metrics.advanceX * scale;
	}
	return placements;
}

void registerScene(App& application, bool hasImage) {
	auto& viewports = checked(application.viewPorts()).get();
	auto placements = prepareLabel(checked(application.fonts()).get());
	checked(viewports.create(
		"common/source", ViewPortCreateInfo{.clearColor = {0.015f, 0.025f, 0.04f, 1},
											.logicalExtent = {320, 200},
											.pixelExtent = {320, 200},
											.sizingPolicy = ViewportSizingPolicy::FixedPixels}));
	auto* source = checked(viewports.getViewPort("common/source"));
	checked(source->setPrepareCallback([glyphs = std::move(placements), hasImage](
										   CommonViewportContext& context) noexcept -> Status {
		const auto run = context.resources().useGlyphRun({.glyphs = glyphs});
		if (!run)
			return unexpectedError(run.error());
		const std::array<ViewportCommand, 4> geometry{
			ViewportRectangle{.bounds = {20, 20, 132, 88},
							  .cornerRadii = {14, 14, 14, 14},
							  .colorRgba8 = 0xff644020u},
			ViewportRectangle{.bounds = {20, 20, 132, 88},
							  .cornerRadii = {14, 14, 14, 14},
							  .borderWidths = {2, 2, 2, 2},
							  .colorRgba8 = 0xffd0a060u,
							  .border = true},
			ViewportRectangle{.bounds = {180, 24, 94, 82}, .colorRgba8 = 0xff0000ffu}, *run};
		const auto drawn = context.draw(geometry);
		if (!drawn)
			return drawn;
#if FLOWUI_INCLUDE_ICON_MANAGER
		const auto icon = context.resources().useIcon(
			ResourceKey{"common/check"}.withDomain(ResourceDomain::Icon), {32, 32});
		if (!icon)
			return unexpectedError(icon.error());
		const std::array<ViewportCommand, 1> iconCommand{
			ViewportImage{.image = *icon, .bounds = {250, 140, 32, 32}}};
		const auto iconDrawn = context.draw(iconCommand);
		if (!iconDrawn)
			return iconDrawn;
#endif
		if (hasImage) {
			const auto image = context.resources().useImage(
				ResourceKey{"common/photo"}.withDomain(ResourceDomain::Image));
			if (!image)
				return unexpectedError(image.error());
			const std::array<ViewportCommand, 1> imageCommand{
				ViewportImage{.image = *image, .bounds = {176, 128, 64, 48}}};
			return context.draw(imageCommand);
		}
		return {};
	}));
	const std::array<ViewportImageSource, 1> inputs{source->imageSource()};
	checked(viewports.create("common/composed",
							 ViewPortCreateInfo{.logicalExtent = {360, 240}, .inputs = {inputs}}));
	checked(
		checked(viewports.getViewPort("common/composed"))
			->setPrepareCallback([producer = source->imageSource()](
									 CommonViewportContext& context) noexcept -> Status {
				const auto image = context.resources().useViewport(producer);
				if (!image)
					return unexpectedError(image.error());
				const std::array<ViewportCommand, 5> commands{
					ViewportPushClip{{8, 8, 344, 224}},
					ViewportPushTransform{{.xx = 0.9f, .yy = 0.9f, .tx = 24, .ty = 8}},
					ViewportImage{.image = *image, .bounds = {0, 0, 320, 200}},
					ViewportPopTransform{}, ViewportPopClip{}};
				return context.draw(commands);
			}));
}
} // namespace

int main(int argumentCount, char** arguments) {
	try {
		bool smoke = false;
		bool stress = false;
		std::string_view imagePath;
		for (int argument = 1; argument < argumentCount; ++argument) {
			if (std::string_view(arguments[argument]) == "--smoke")
				smoke = true;
			else if (std::string_view(arguments[argument]) == "--stress")
				stress = true;
			else
				imagePath = arguments[argument];
		}
		AppConfig configuration{};
		configuration.window.title =
			"Common viewport: primitives, managed glyphs and producer composition";
		App application = checked(makeApplication(configuration));
		if (!imagePath.empty())
			checked(checked(application.images()).get().registerImage("common/photo", imagePath));
#if FLOWUI_INCLUDE_ICON_MANAGER
		checked(
			checked(application.icons())
				.get()
				.registerSvg(
					"common/check",
					R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32" viewBox="0 0 32 32"><path d="M5 16l7 7L27 7" fill="none" stroke="#69e0b0" stroke-width="4"/></svg>)svg"));
#endif
		registerScene(application, !imagePath.empty());
		uint32_t frames = 0;
		const uint32_t frameLimit = stress ? 600u : 3u;
		const bool bounded = smoke || stress;
		const auto smokeDeadline =
			std::chrono::steady_clock::now() + std::chrono::seconds(stress ? 120 : 10);
		while (!checked(application.shouldClose()) && (!bounded || frames < frameLimit)) {
			const auto began = application.beginFrame();
			if (!began && began.error().code == ErrorCode::FrameNotReady &&
				(!bounded || std::chrono::steady_clock::now() < smokeDeadline))
				continue;
			checked(began);
			auto& ui = checked(application.ui()).get();
			Clay_ElementDeclaration preview{};
			preview.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0)};
			preview.image.imageData = ui.imageData(
				checked(checked(application.viewPorts()).get().getTexture("common/composed")));
			CLAY(ui.toClaySID("common-viewport-demo"), preview) {}
			const auto ended = application.endFrame();
			// A first size-dependent icon raster queues an upload during preparation. Its
			// canceled frame is retried after the ordinary event pump observes completion.
			if (!ended && ended.error().code == ErrorCode::FrameNotReady &&
				(!bounded || std::chrono::steady_clock::now() < smokeDeadline))
				continue;
			checked(ended);
			checked(application.drawFrame());
			++frames;
			if (stress && frames % 60u == 0u) {
				const auto secondary =
					checked(application.createWindow("Renderer migration stress", 160, 120));
				for (uint32_t secondaryFrame = 0; secondaryFrame < 8u; ++secondaryFrame) {
					checked(application.pollEvents());
					checked(application.runFrame(secondary, [](UiManager& ui, WindowId) {
						Clay_ElementDeclaration rectangle{};
						rectangle.layout.sizing = {.width = CLAY_SIZING_FIXED(80),
												   .height = CLAY_SIZING_FIXED(60)};
						rectangle.backgroundColor = {24, 96, 180, 255};
						CLAY(ui.toClaySID("migration-stress-rectangle"), rectangle) {}
					}));
				}
				checked(application.destroyWindow(secondary));
#if FLOWUI_INCLUDE_ICON_MANAGER
				auto& icons = checked(application.icons()).get();
				if (!checked(icons.remove("common/check")))
					throw std::runtime_error("stress icon registration disappeared");
				checked(icons.registerSvg(
					"common/check",
					R"svg(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32"><rect x="4" y="4" width="24" height="24" rx="5" fill="#69e0b0"/></svg>)svg"));
#endif
			}
		}
		if (stress) {
			if (frames != frameLimit)
				throw std::runtime_error("stress window closed before all frames executed");
			const auto completionDeadline =
				std::chrono::steady_clock::now() + std::chrono::seconds(10);
			auto diagnostics = checked(application.rendererDiagnostics());
			while (diagnostics.completedSubmissionCount != diagnostics.acceptedSubmissionCount &&
				   std::chrono::steady_clock::now() < completionDeadline) {
				checked(application.pollEvents());
				diagnostics = checked(application.rendererDiagnostics());
			}
			if (diagnostics.lost || diagnostics.quarantinedSubmissionCount != 0 ||
				diagnostics.rejectedSubmissionCount != 0 ||
				diagnostics.completedSubmissionCount != diagnostics.acceptedSubmissionCount ||
				diagnostics.acceptedSubmissionCount < frameLimit + 80u)
				throw std::runtime_error("stress did not retire every accepted submission cleanly");
			std::cout << "Stress completed " << frames << " main frames, 80 secondary frames, "
					  << diagnostics.acceptedSubmissionCount << " accepted and "
					  << diagnostics.completedSubmissionCount << " completed submissions\n";
		}
		return 0;
	} catch (const std::exception& error) {
		std::cerr << "Common viewport example failed: " << error.what() << '\n';
		return 1;
	}
}
