#pragma once

#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "TestHarness.hpp"
#include "recording/RecordingPlatformProvider.hpp"
#include "recording/RecordingRendererService.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>

#if FLOWUI_INCLUDE_ICON_MANAGER
namespace FlowUi::test::recording_resources {

/** Keep portable logical names independent from application-owned publications and leases. */
inline void verifyIndependentApplicationResources() {
	constexpr ResourceKey shared{"recording.two-app-resource"};
	AppConfig configuration;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	auto firstApp = test::requireValue(makeApplication(configuration));
	auto* firstRenderer = RendererService::activeService();
	auto secondApp = test::requireValue(makeApplication(configuration));
	auto* secondRenderer = RendererService::activeService();
	FLOWUI_CHECK(firstRenderer && secondRenderer && firstRenderer != secondRenderer);
	const auto evidenceDirectory = std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) /
								   ".flowui/agentic/verification/resource-ids2/results" /
								   (FLOW_UI_DEV_MODE ? "recording-dev" : "recording-production") /
								   "cases";
	std::filesystem::create_directories(evidenceDirectory);
	const auto firstPath = evidenceDirectory / "two-app-first.ppm";
	const auto secondPath = evidenceDirectory / "two-app-second.ppm";
	const auto writeImage = [](const std::filesystem::path& path, uint32_t width) {
		std::ofstream stream(path, std::ios::binary);
		stream << "P6\n" << width << " 1\n255\n";
		constexpr std::array<unsigned char, 6> pixels{255, 0, 0, 0, 255, 0};
		stream.write(reinterpret_cast<const char*>(pixels.data()), width * 3);
		FLOWUI_CHECK(stream.good());
	};
	writeImage(firstPath, 1);
	writeImage(secondPath, 2);
	auto& firstImages = test::requireValue(firstApp.images()).get();
	auto& secondImages = test::requireValue(secondApp.images()).get();
	FLOWUI_CHECK(test::requireValue(firstImages.register_image_file(shared, firstPath)));
	FLOWUI_CHECK(test::requireValue(secondImages.register_image_file(shared, secondPath)));
	const auto firstImage = test::requireValue(firstImages.getTexture(shared));
	const auto secondImage = test::requireValue(
		secondImages.getTexture(ResourceKey::fromName("recording.two-app-resource")));
	FLOWUI_CHECK(firstImage.sourceKey == secondImage.sourceKey);
	FLOWUI_CHECK(firstImage.sourceWidth == 1 && secondImage.sourceWidth == 2);
	FLOWUI_CHECK(firstImage.storageDomainIdentity != secondImage.storageDomainIdentity);
	auto& firstViewports = test::requireValue(firstApp.viewPorts()).get();
	auto& secondViewports = test::requireValue(secondApp.viewPorts()).get();
	FLOWUI_CHECK(test::requireValue(firstViewports.create(shared)));
	FLOWUI_CHECK(test::requireValue(secondViewports.create(shared)));
	auto& firstStorage = *renderer::ViewportManagerAccess::registry(firstViewports)->storage;
	auto& secondStorage = *renderer::ViewportManagerAccess::registry(secondViewports)->storage;
	auto retainedFirstImage = firstImage;
	retainedFirstImage.handle = test::requireValue(firstStorage.snapshotTexture(firstImage.handle));
	FLOWUI_CHECK(test::requireValue(firstImages.removeImage(shared)));
	FLOWUI_CHECK(!test::requireValue(firstImages.contains(shared)));
	FLOWUI_CHECK(test::requireValue(secondImages.contains(shared)));
	FLOWUI_CHECK(firstStorage.textureMetadata(retainedFirstImage.handle).sourceWidth == 1);

	const auto renderSecondImage = [&](TextureRef source, bool expectForeignRejection) {
		secondRenderer->advanceCompletions();
		FLOWUI_CHECK(secondApp.pollEvents());
		FLOWUI_CHECK(secondApp.beginFrame());
		auto& ui = test::requireValue(secondApp.ui()).get();
		Clay_ElementDeclaration visual{};
		visual.layout.sizing = {CLAY_SIZING_FIXED(32), CLAY_SIZING_FIXED(16)};
		visual.image.imageData = ui.imageData(source);
		if (!expectForeignRejection) {
			const auto& local = *static_cast<const TextureRef*>(visual.image.imageData);
			FLOWUI_CHECK(local.sourceWidth == 2 && local.handle == secondImage.handle);
			FLOWUI_CHECK(local.storageDomainIdentity == secondImage.storageDomainIdentity);
		}
		CLAY(CLAY_ID("recording.two-app.image"), visual) {}
		const auto ended = secondApp.endFrame();
		if (expectForeignRejection) {
			FLOWUI_CHECK(!ended && ended.error().code == ErrorCode::ResourceHandleInvalid);
			return;
		}
		FLOWUI_CHECK(ended);
		FLOWUI_CHECK(secondApp.drawFrame());
	};
	const auto tracesBeforeForeign = secondRenderer->traces().size();
	renderSecondImage(retainedFirstImage, true);
	FLOWUI_CHECK(secondRenderer->traces().size() == tracesBeforeForeign);
	// Drop publication ownership intentionally by constructing an unresolved logical selector.
	renderSecondImage(TextureRef::fromStable(ResourceDomain::Image, firstImage.sourceKey), false);
	secondRenderer->advanceCompletions();
	FLOWUI_CHECK(secondApp.pollEvents());

	const auto firstJob = firstStorage.beginJob(firstApp.mainWindowId(), {});
	const auto secondJob = secondStorage.beginJob(secondApp.mainWindowId(), {});
	const auto firstLease = firstStorage.sealJob(firstJob);
	const auto secondLease = secondStorage.sealJob(secondJob);
	const auto foreignFirstLease = secondStorage.reserveSubmission(firstLease);
	const auto foreignSecondLease = firstStorage.reserveSubmission(secondLease);
	FLOWUI_CHECK(!foreignFirstLease && !foreignSecondLease);
	FLOWUI_CHECK(foreignFirstLease.error().code == ErrorCode::StorageFrameProtocolViolation);
	FLOWUI_CHECK(foreignSecondLease.error().code == ErrorCode::StorageFrameProtocolViolation);
	auto firstReservation = test::requireValue(firstStorage.reserveSubmission(firstLease));
	auto secondReservation = test::requireValue(secondStorage.reserveSubmission(secondLease));
	FLOWUI_CHECK(firstStorage.abortSubmission(std::move(firstReservation)));
	FLOWUI_CHECK(secondStorage.abortSubmission(std::move(secondReservation)));
	firstStorage.cancelFrame(firstJob);
	secondStorage.cancelFrame(secondJob);
	firstStorage.releaseAnonymousTexture(retainedFirstImage.handle);
	FLOWUI_CHECK(test::requireValue(secondImages.removeImage(shared)));
	FLOWUI_CHECK(test::requireValue(firstViewports.remove(shared)));
	FLOWUI_CHECK(test::requireValue(secondViewports.remove(shared)));
	std::error_code cleanupError;
	FLOWUI_CHECK(std::filesystem::remove(firstPath, cleanupError) && !cleanupError);
	FLOWUI_CHECK(std::filesystem::remove(secondPath, cleanupError) && !cleanupError);
}

/** Resolve one authored spelling through all nine domains and consume their independent payloads.
 */
inline void verifySameNameAcrossResourceDomains(App& app) {
	constexpr ResourceKey shared{"recording.shared-resource"};
	const auto runtimeShared = ResourceKey::fromName("recording.shared-resource");
	const auto sourceDirectory = std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY);
	const auto evidenceDirectory =
		sourceDirectory / ".flowui/agentic/verification/resource-ids2/results" /
		(FLOW_UI_DEV_MODE ? "recording-dev" : "recording-production") / "cases";
	std::filesystem::create_directories(evidenceDirectory);
	const auto imagePath = evidenceDirectory / "same-name.ppm";
	{
		std::ofstream imageFile(imagePath, std::ios::binary);
		imageFile << "P6\n2 1\n255\n";
		constexpr std::array<unsigned char, 6> pixels{255, 0, 0, 0, 255, 0};
		imageFile.write(reinterpret_cast<const char*>(pixels.data()), pixels.size());
		FLOWUI_CHECK(imageFile.good());
	}
	auto& images = test::requireValue(app.images()).get();
	FLOWUI_CHECK(test::requireValue(images.register_image_file(shared, imagePath)));
	const auto image = test::requireValue(images.getTexture(runtimeShared));
	FLOWUI_CHECK(image.handle && image.sourceWidth == 2 && image.sourceHeight == 1);
	FLOWUI_CHECK(test::requireValue(images.contains(shared)));

	auto& icons = test::requireValue(app.icons()).get();
	FLOWUI_CHECK(test::requireValue(icons.registerSvg(
		shared,
		R"(<svg xmlns="http://www.w3.org/2000/svg" width="16" height="16" viewBox="0 0 16 16"><rect width="16" height="16" fill="#0044ff"/></svg>)")));
	const auto icon = test::requireValue(icons.textureRef(runtimeShared));
	FLOWUI_CHECK(icon.handle && icon.handle != image.handle);
	FLOWUI_CHECK(test::requireValue(icons.contains(shared)));

	auto& fonts = test::requireValue(app.fonts()).get();
	const FontFamilyCreateInfo family{
		.faces = {FontFaceCreateInfo{.path = sourceDirectory / "assets/fonts/Inter.arfont"}}};
	const auto familyId = test::requireValue(fonts.createFamily(shared, family));
	const auto face = test::requireValue(fonts.resolveFont(runtimeShared));
	FLOWUI_CHECK(test::requireValue(fonts.getFamilyId(runtimeShared)) == familyId);
	FLOWUI_CHECK(face == test::requireValue(fonts.resolveFont(familyId)));
	const auto glyphs = test::requireValue(fonts.glyphCatalogue(face));
	FLOWUI_CHECK(!glyphs.empty() && fonts.getFontById(face));

	auto& actions = test::requireValue(app.actions()).get();
	int appInvocations = 0;
	const auto retainedAction = test::requireValue(actions.appActions().bind(
		shared, [](int& count) noexcept { ++count; }, std::ref(appInvocations)));
	FLOWUI_CHECK(actions.appActions().invoke(retainedAction) == ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(appInvocations == 1);
	bool uiToggled = false;
	const auto recipe = UiAction(shared, [](bool& open) noexcept { open = !open; });
	const auto directCall = test::requireValue(actions.uiActions().make(recipe, uiToggled));
	FLOWUI_CHECK(actions.invoke(ActionCall{directCall}) == ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(uiToggled && appInvocations == 1);

	const WindowId window = app.mainWindowId();
	auto& ui = test::requireValue(app.ui(window)).get();
	const ShortcutChord chord{.key = keyCode(Key::F8)};
	const auto shortcut = test::requireValue(
		ui.shortcuts().registerShortcut(shared, chord, ShortcutScope::Global, 100, retainedAction));
	FLOWUI_CHECK(test::requireValue(ui.shortcuts().findShortcut(runtimeShared)) == shortcut);

	struct SharedThemePayload {
		int marker = 91;
	};
	auto& themes = test::requireValue(app.themes()).get();
	FLOWUI_CHECK(themes.registerTheme<SharedThemePayload>(shared, SharedThemePayload{}));
	FLOWUI_CHECK(
		test::requireValue(themes.getTheme<SharedThemePayload>(runtimeShared)).get().marker == 91);
	FLOWUI_CHECK(themes.updateTheme<SharedThemePayload>(
		runtimeShared, [](SharedThemePayload& payload) { payload.marker = 92; }));

	uint32_t viewportInvocations = 0;
	auto& viewports = test::requireValue(app.viewPorts(window)).get();
	FLOWUI_CHECK(test::requireValue(
		viewports.create(shared,
						 {.logicalExtent = {64, 32},
						  .pixelExtent = {64, 32},
						  .sizingPolicy = ViewportSizingPolicy::FixedPixels},
						 [&viewportInvocations](CommonViewportContext& context) noexcept -> Status {
							 ++viewportInvocations;
							 const std::array<ViewportCommand, 1> commands{ViewportRectangle{
								 .bounds = {0, 0, 64, 32}, .colorRgba8 = 0xff00ff00u}};
							 return context.draw(commands);
						 })));
	const auto viewport = test::requireValue(viewports.getTexture(runtimeShared));
	FLOWUI_CHECK(viewport.handle && viewport.handle != image.handle &&
				 viewport.handle != icon.handle);

	const auto render = [&](bool editField) {
		RendererService::activeService()->advanceCompletions();
		FLOWUI_CHECK(app.pollEvents());
		const auto began = app.beginFrame(window);
		if (!began && began.error().code == ErrorCode::FrameNotReady)
			return false;
		FLOWUI_CHECK(began);
		auto& activeUi = test::requireValue(app.ui(window)).get();
		FieldRequest request{
			.initialText = "shared field",
			.layout = {.fontId = face, .viewportWidth = 200, .viewportHeight = 28},
			.textElementId = CLAY_ID("recording.shared.field.text"),
			.contentElementId = CLAY_ID("recording.shared.field.content"),
		};
		auto field = activeUi.inputFields().requestField(runtimeShared, request);
		if (editField && test::requireValue(field.text.copy()) != "shared edited") {
			FLOWUI_CHECK(activeUi.inputFields().replaceText(shared, "shared edited"));
			field = activeUi.inputFields().requestField(shared, request);
		}
		FLOWUI_CHECK(test::requireValue(field.text.copy()) ==
					 (editField ? "shared edited" : "shared field"));
		FLOWUI_CHECK(!field.visibleLines.empty());
		const auto& line = field.visibleLines.front();
		Clay_ElementDeclaration content{};
		content.layout.sizing = {CLAY_SIZING_FIXED(200), CLAY_SIZING_FIXED(28)};
		CLAY(request.contentElementId, content) {
			CLAY(request.textElementId, line.declaration) {
				Clay_TextElementConfig style{};
				style.fontId = face;
				style.fontSize = request.layout.fontSize;
				CLAY_TEXT(activeUi.toClayString(line.text), CLAY_TEXT_CONFIG(style));
			}
		}
		FLOWUI_CHECK(activeUi.inputFields().submitTextSpan(
			field.field, {.logicalRange = line.logicalRange,
						  .textElementId = request.textElementId,
						  .visualLineIndex = line.visualLineIndex}));
		Clay_ElementDeclaration visual{};
		visual.layout.sizing = {CLAY_SIZING_FIXED(64), CLAY_SIZING_FIXED(32)};
		visual.image.imageData = activeUi.imageData(image);
		CLAY(CLAY_ID("recording.shared.image"), visual) {}
		visual.image.imageData = activeUi.imageData(icon);
		CLAY(CLAY_ID("recording.shared.icon"), visual) {}
		visual.image.imageData = activeUi.imageData(viewport);
		CLAY(CLAY_ID("recording.shared.viewport"), visual) {}
		const auto ended = app.endFrame(window);
		if (!ended && ended.error().code == ErrorCode::FrameNotReady)
			return false;
		FLOWUI_CHECK(ended);
		const auto drawn = app.drawFrame(window);
		if (!drawn && drawn.error().code == ErrorCode::FrameNotReady)
			return false;
		FLOWUI_CHECK(drawn);
		return true;
	};
	bool rendered = false;
	for (uint32_t attempt = 0; attempt < 32 && !rendered; ++attempt)
		rendered = render(false);
	FLOWUI_CHECK(rendered && viewportInvocations > 0);
	FLOWUI_CHECK(test::requireValue(themes.getTheme<SharedThemePayload>(shared)).get().marker ==
				 92);
	auto* host =
		static_cast<RecordingWindowState*>(test::requireValue(app.nativeWindowHandle(window)));
	FLOWUI_CHECK(
		host->queueInputForTest(KeyEvent{.target = window, .key = Key::F8, .pressed = true}));
	rendered = false;
	for (uint32_t attempt = 0; attempt < 32 && !rendered; ++attempt)
		rendered = render(true);
	FLOWUI_CHECK(rendered && appInvocations == 2 && uiToggled);
	const auto traces = RendererService::activeService()->traces();
	FLOWUI_CHECK(std::ranges::any_of(traces, [&](const auto& trace) {
		return !trace->offscreen && trace->window == window && trace->presented &&
			   std::ranges::any_of(
				   trace->resources,
				   [&](const auto& resource) { return resource.texture == image.handle; }) &&
			   std::ranges::count_if(trace->primitives, [](const auto& primitive) {
				   return primitive.kind == detail::render::PrimitiveKind::Image;
			   }) >= 3;
	}));
	FLOWUI_CHECK(
		host->queueInputForTest(KeyEvent{.target = window, .key = Key::F8, .pressed = false}));
	FLOWUI_CHECK(test::requireValue(ui.shortcuts().unregisterShortcut(shortcut)));
	FLOWUI_CHECK(test::requireValue(actions.appActions().unbind(shared)));
	FLOWUI_CHECK(ui.inputFields().removeField(shared));
	FLOWUI_CHECK(test::requireValue(viewports.remove(shared)));
	FLOWUI_CHECK(test::requireValue(icons.remove(shared)));
	FLOWUI_CHECK(test::requireValue(images.removeImage(shared)));
	std::error_code cleanupError;
	FLOWUI_CHECK(std::filesystem::remove(imagePath, cleanupError) && !cleanupError);
	RendererService::activeService()->advanceCompletions();
}

} // namespace FlowUi::test::recording_resources
#endif
