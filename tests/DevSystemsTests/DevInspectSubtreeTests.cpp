#include "../TestHarness.hpp"
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdlib>
#include <iostream>
#include <memory>

#include "FlowUi/Private/Contracts/renderer/RetainedRenderPacket.hpp"
#include "FlowUi/Private/Core/application/AppConstructionBridge.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererServiceSelection.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererViewportSelection.hpp"
#include <FlowUi/Public/Core/application/Flow.hpp>
#include "devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.hpp"
#include "devSystems/devInterface/Inspect/Workbench/DevPreviewViewPortRendering.hpp"

namespace {
template <typename Value>
void require(const Value& condition, const char* message) {
	if (condition) return;
	std::cerr << message << '\n';
	std::exit(1);
}

// Like Demo, this Flow element delegates layout without emitting its own Clay ID.
struct DelegatingRoot {
	using BuildContext = FlowUi::ElementBuildContext<DelegatingRoot>;
	static constexpr FlowUi::FlowDefinitionID definitionId =
		FlowUi::DefinitionID("tests.inspect.delegating_root");
	static void buildElement(BuildContext& context) {
		Clay_ElementDeclaration child{};
		child.layout.sizing = {CLAY_SIZING_FIXED(100), CLAY_SIZING_FIXED(100)};
		CLAY(::FlowUi::test::requireValue(context.clayID("child")), child);
	}
};
inline constexpr DelegatingRoot delegating_root{};

void verifyPendingColorReplay(FlowUi::App& app, FlowUi::UiManager& ui) {
	namespace renderer = FlowUi::detail::renderer;
	namespace render = FlowUi::detail::render;
	namespace storage = FlowUi::detail::storage;
	namespace dev = FlowUi::devSystems;
	using namespace FlowUi::devSystems::interface_elements;
	const auto window = app.mainWindowId();
	const auto inspector = FlowUi::test::requireValue(app.createWindowLikeMain());
	auto& viewports = FlowUi::test::requireValue(app.viewPorts(window)).get();
	auto* registry = renderer::ViewportManagerAccess::registry(viewports);
	require(registry && registry->storage, "Replay regression requires the app's attached storage");
	auto& resources = *registry->storage;
	const auto drawReplay = [&](FlowUi::TextureRef texture = {}) {
		// The explicit window overload avoids polling and submitting the queued upload.
		require(app.beginFrame(window), "Replay source frame must begin");
		const auto root = ui.toClaySID("test.inspect.replay_upload");
		Clay_ElementDeclaration declaration{};
		declaration.layout.sizing = {CLAY_SIZING_FIXED(32), CLAY_SIZING_FIXED(32)};
		declaration.backgroundColor = {17, 44, 80, 255};
		if (texture.handle)
			declaration.image.imageData = ui.imageData(texture);
		CLAY(root, declaration) {}
		const std::array commandIds{root.id};
		require(app.requestDevUiReplay(window, 1, commandIds, {0, 0, 32, 32}),
			"Replay source request must be accepted");
		require(app.endFrame(window), "Replay preparation must allow the source frame to finish");
		require(app.drawFrame(window), "Replay preparation must allow the source frame to render");
	};
	drawReplay();
	const auto previous = app.devUiReplaySource(window);
	require(previous, "Initial replay must publish a solid rectangle");

	const auto image = resources.createImage(storage::ImageDesc{});
	const auto view = resources.createImageView(image, storage::ImageViewDesc{});
	const auto sampler = resources.acquireSampler(storage::SamplerDesc{});
	const auto texture = resources.createAnonymousTexture({.imageView = view, .sampler = sampler,
		.sourceWidth = 1, .sourceHeight = 1});
	constexpr std::array pixels{std::byte{96}, std::byte{32}, std::byte{24}, std::byte{255}};
	const auto blob = resources.createBlob(pixels, 0);
	(void)resources.enqueueUpload({.byteCount = pixels.size(), .source = blob,
		.destinationImage = image, .releaseSourceWhenComplete = true});
	require(resources.textureMetadata(texture).state != storage::ResourceState::Ready,
		"The color upload must still be queued when replay is frozen");
	const FlowUi::TextureRef reference{.handle = texture,
		.storageDomainIdentity = resources.storageDomainIdentity(), .sourceWidth = 1, .sourceHeight = 1};
	drawReplay(reference);
	const auto pending = app.devUiReplaySource(window);
	dev::DevInterfaceState inspect{};
	inspect.selectedWindowId = window;
	DevPreviewState preview{};
	preview.lastSelectedNodeKey = 1;
	const auto previewRenderer = std::make_shared<dev::DevPreviewViewPortRenderer>();
	require(app.beginFrame(inspector), "Inspector must begin while source upload is pending");
	auto& inspectorUi = FlowUi::test::requireValue(app.ui(inspector)).get();
	inspectorUi.createElement(kDevPreviewCanvas, "pending-color-canvas").setParameters({
		.inspect = {.app = &app, .interfaceState = &inspect},
		.preview = &preview, .viewportRenderer = previewRenderer}).draw();
	const auto previewFrame = app.endFrame(inspector);
	if (!previewFrame) {
		const auto error = previewFrame.error();
		std::cerr << FlowUi::errorName(error.code) << " at " << FlowUi::errorSiteName(error.site) << '\n';
	}
	require(previewFrame, "The inspector preview must prepare while source upload is pending");
	require(app.drawFrame(inspector), "The inspector preview must draw while source upload is pending");
	require(pending.publication == previous.publication && pending.captureSerial == previous.captureSerial,
		"Pending color upload must preserve the previous inspector replay");

	auto& service = FlowUi::test::requireValue(FlowUi::detail::AppConstructionBridge::viewportRenderer(app)).get();
	require(service.drainTransfers(), "Replay test must retire the pending upload");
	require(resources.textureMetadata(texture).state == storage::ResourceState::Ready,
		"The color texture must be ready after transfer completion");
	drawReplay(reference);
	const auto ready = app.devUiReplaySource(window);
	require(ready && ready.captureSerial > previous.captureSerial &&
		std::ranges::any_of(ready.publication->resources, [&](const render::PacketResource& resource) {
			return resource.role == render::PacketResourceRole::ColorTexture && resource.texture &&
				resource.texture != texture &&
				resources.textureMetadata(resource.texture).state == storage::ResourceState::Ready;
		}), "A ready color texture must publish a new, sampled inspector replay");
	resources.releaseAnonymousTexture(texture);
	resources.releaseSampler(sampler);
	resources.releaseImageView(view);
	resources.releaseImage(image);
	require(app.destroyWindow(inspector), "Replay inspector window must close cleanly");
}
}

int main() {
	FlowUi::AppConfig config{};
	config.window.title = "Inspector subtree regression";
	config.window.width = 320;
	config.window.height = 240;
	config.renderer.enableValidation = false;
	auto app = ::FlowUi::test::requireValue(FlowUi::makeApplication(config));
	auto& ui = ::FlowUi::test::requireValue(app.ui()).get();
	require(app.beginFrame(), "Initial frame must begin");
	ui.createElement(delegating_root, "root").draw();
	require(app.endFrame(), "Initial frame must end");
	require(app.drawFrame(), "Initial frame must render");
	const auto& snapshot = ui.devTreeSnapshot();
	const auto selected = snapshot.flow.nodes.front().instance;
	require(snapshot.flow.nodes.front().clayRoot ==
		FlowUi::devSystems::tooling::InvalidClayNode, "Root must lack an exact Clay root");
	FlowUi::devSystems::DevInterfaceState state{};
	state.selectedWindowId = app.mainWindowId();
	require(app.beginFrame(), "Inspector frame must begin");
	for (const bool select_root : {false, true}) {
		state.selectedElementId = select_root ? FlowUi::FlowElementID{.value = selected.value} : FlowUi::FlowElementID{};
		const auto parent_id = Clay_GetOpenElementId();
		ui.createElement(FlowUi::devSystems::interface_elements::kDevClaySubTree,
			FlowUi::Indexed("subtree", select_root ? 1 : 0))
			.setParameters({.app = &app, .interfaceState = &state}).draw();
		require(Clay_GetOpenElementId() == parent_id,
			"Subtree fallback must close its Clay container before returning");
	}
	require(app.endFrame(), "Inspector frame must finish without crashing");
	require(app.drawFrame(), "Inspector frame must render");
	verifyPendingColorReplay(app, ui);
}
