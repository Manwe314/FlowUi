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

struct PreviewPayload {
	float horizontalOffset = 0;
};

[[nodiscard]] CommonViewportHandle<PreviewPayload> registerScene(App& application, bool hasImage) {
	auto& viewports = checked(application.viewPorts()).get();
	auto placements = prepareLabel(checked(application.fonts()).get());
	auto renderSource = [glyphs = std::move(placements), hasImage](
		ViewportContext& context, const std::monostate&) noexcept
		-> Result<std::span<const ViewportPrimitive>> {
		auto& output = context.buffer();
		const auto panel = output.solid({.placement = {.bounds = {20, 20, 132, 88}},
			.cornerRadii = {14, 14, 14, 14}, .borderWidths = {2, 2, 2, 2},
			.fillRgba8 = 0xff644020u, .borderRgba8 = 0xffd0a060u});
		if (!panel)
			return unexpectedError(panel.error());
		const auto block = output.solid({.placement = {.bounds = {180, 24, 94, 82}},
			.fillRgba8 = 0xff0000ffu});
		if (!block)
			return unexpectedError(block.error());
		for (const auto& glyph : glyphs) {
			const auto use = context.resources().useGlyph(glyph.glyph);
			if (!use)
				return unexpectedError(use.error());
			const auto placed = output.glyph({.placement = {.bounds = glyph.bounds}, .glyph = *use});
			if (!placed)
				return unexpectedError(placed.error());
		}
#if FLOWUI_INCLUDE_ICON_MANAGER
		const auto icon = context.resources().useIcon(
			ResourceKey{"common/check"}.withDomain(ResourceDomain::Icon), {32, 32});
		if (!icon)
			return unexpectedError(icon.error());
		const auto iconDrawn = output.image({.image = *icon, .placement = {.bounds = {250, 140, 32, 32}}});
		if (!iconDrawn)
			return unexpectedError(iconDrawn.error());
#endif
		if (hasImage) {
			const auto image = context.resources().useImage(
				ResourceKey{"common/photo"}.withDomain(ResourceDomain::Image));
			if (!image)
				return unexpectedError(image.error());
			const auto drawn = output.image({.image = *image, .placement = {.bounds = {176, 128, 64, 48}}});
			if (!drawn)
				return unexpectedError(drawn.error());
		}
		return output.finish();
	};
	const auto source = checked(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(renderSource)>{
			.settings = {.camera = {.center = {160, 100}}, .clearColor = {0.015f, 0.025f, 0.04f, 1},
				.fixedPixelExtent = {320, 200}, .sizingPolicy = ViewportSizingPolicy::FixedPixels},
			.key = "common/source", .render = std::move(renderSource)}));
	const std::array inputs{source.imageSource()};
	auto renderPreview = [producer = source.imageSource()](ViewportContext& context,
		const PreviewPayload& payload) noexcept -> Result<std::span<const ViewportPrimitive>> {
		const auto image = context.resources().useViewport(producer);
		if (!image)
			return unexpectedError(image.error());
		const auto clip = context.worldToSurface(ViewportRect{8, 8, 344, 224});
		if (!clip)
			return unexpectedError(clip.error());
		auto& output = context.buffer();
		const auto drawn = output.image({.image = *image,
			.placement = {.bounds = {24 + payload.horizontalOffset, 8, 288, 180}, .surfaceClip = *clip}});
		if (!drawn)
			return unexpectedError(drawn.error());
		for (const auto& pointer : context.pointers()) {
			if (!pointer.routedToOccurrence || !pointer.candidatePosition || !pointer.candidatePosition->inside)
				continue;
			const auto position = pointer.candidatePosition->surface;
			const auto marker = output.solid({.placement = {.bounds = {position.x - 3, position.y - 3, 6, 6},
				.space = ViewportSpace::SurfacePixels}, .fillRgba8 = 0xff80e8ffu});
			if (!marker)
				return unexpectedError(marker.error());
		}
		return output.finish();
	};
	return checked(viewports.registerCommon(CommonViewportDefinition<PreviewPayload, decltype(renderPreview)>{
		.settings = {.camera = {.center = {180, 120}, .viewExtent = {360, 240}}, .inputs = {inputs}},
		.key = "common/composed", .render = std::move(renderPreview)}));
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
		const auto viewport = registerScene(application, !imagePath.empty());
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
			Clay_ElementDeclaration row{};
			row.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0)};
			row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
			CLAY(ui.toClaySID("common-viewport-demo"), row) {
				Clay_ElementDeclaration mirrorBranch{};
				mirrorBranch.layout.sizing = {.width = CLAY_SIZING_FIXED(176), .height = CLAY_SIZING_GROW(0)};
				CLAY(ui.toClaySID("common-mirror-branch"), mirrorBranch) {
					const auto id = ui.toClaySID("common-mirror");
					Clay_ElementDeclaration mirror{};
					mirror.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(116)};
					mirror.image.imageData = checked(ui.imageData(viewport, id));
					CLAY(id, mirror) {}
				}
				const auto id = ui.toClaySID("common-home");
				Clay_ElementDeclaration preview{};
				preview.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0)};
				preview.image.imageData = checked(ui.imageData(viewport, PreviewPayload{float(frames % 30)}, id));
				CLAY(id, preview) {}
			}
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
