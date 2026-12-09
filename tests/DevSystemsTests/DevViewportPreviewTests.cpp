#include "../TestHarness.hpp"
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#if FLOWUI_RENDERER_VULKAN
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#endif
#if defined(FLOWUI_TEST_RECORDING_RENDERER)
#include "recording/RecordingPlatformProvider.hpp"
#include "recording/RecordingRendererService.hpp"
#endif
#include "FlowUi/Private/Contracts/renderer/RetainedRenderPacket.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportManagerAccess.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererViewportSelection.hpp"
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevInspectSelectorElements.hpp"
#include "devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.hpp"
#include "devSystems/devInterface/Inspect/Workbench/DevPreviewViewPortRendering.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace {
using namespace FlowUi;
using namespace FlowUi::devSystems;
using namespace FlowUi::devSystems::interface_elements;
namespace render = FlowUi::detail::render;

void checked(Status status) {
	if (!status)
		throw FlowUiException(status.error());
}

void advanceFrame(App& app) {
#if defined(FLOWUI_TEST_RECORDING_RENDERER)
	test::recording_resources::RendererService::activeService()->advanceCompletions();
#endif
	checked(app.pollEvents());
}

struct ReplaySourceElement {
	struct Parameters {
		std::array<uint32_t, 3>* commands = nullptr;
	};
	static constexpr auto definitionId = DefinitionID("test.viewport-preview.source");

	static void buildElement(ElementBuildContext<ReplaySourceElement>& context) {
		const auto rootId = context.clayID();
		const auto firstId = context.uiManager.toClayEID(test::requireValue(context.childID("first")));
		const auto secondId = context.uiManager.toClayEID(test::requireValue(context.childID("second")));
		if (context.params.commands)
			*context.params.commands = {rootId.id, firstId.id, secondId.id};
		Clay_ElementDeclaration root{};
		root.layout.sizing = {CLAY_SIZING_FIXED(96), CLAY_SIZING_FIXED(72)};
		root.layout.padding = {6, 6, 5, 5};
		root.backgroundColor = {17, 44, 80, 255};
		root.clip = {.horizontal = true, .vertical = true};
		CLAY(rootId, root) {
			Clay_ElementDeclaration first{};
			first.layout.sizing = {CLAY_SIZING_FIXED(52), CLAY_SIZING_FIXED(34)};
			first.backgroundColor = {33, 155, 64, 210};
			first.cornerRadius = {3, 5, 7, 9};
			first.clip = {.horizontal = true, .vertical = true};
			CLAY(firstId, first) {
				Clay_ElementDeclaration second{};
				second.layout.sizing = {CLAY_SIZING_FIXED(40), CLAY_SIZING_FIXED(18)};
				second.backgroundColor = {200, 30, 88, 128};
				CLAY(secondId, second) {}
			}
#if FLOW_UI_DEV_CAPTURE_CLAY
			CLAY_TEXT(CLAY_STRING("Preview text"), CLAY_TEXT_CONFIG({
				.textColor = {255, 255, 255, 255}, .fontSize = 12}));
#endif
		}
	}
};
inline constexpr ReplaySourceElement replaySourceElement{};
inline constexpr DevPreviewCanvas previewCanvas{};

[[nodiscard]] bool near(float first, float second) noexcept {
	return std::abs(first - second) < 0.0001f;
}

void verifyPreviewTranslationAndLayering() {
	AppConfig configuration{};
	configuration.window.title = "Common viewport preview parity";
	configuration.window.width = 480;
	configuration.window.height = 320;
	auto app = test::requireValue(makeApplication(configuration));
	const auto sourceWindow = test::requireValue(app.createWindowLikeMain());
	const auto inspectorWindow = app.mainWindowId();
#if defined(FLOWUI_TEST_RECORDING_RENDERER)
	auto* inspectorHost = static_cast<test::recording_resources::RecordingWindowState*>(
		test::requireValue(app.nativeWindowHandle(inspectorWindow)));
	checked(inspectorHost->resizeForTest({480, 320}, {600, 480}, {1.25f, 1.5f}));
#endif
	constexpr auto selectionKey = 11u;
	constexpr auto sourceIdentity = Global<replaySourceElement>("test.viewport-preview.selected");
	DevInterfaceState inspect{};
	inspect.selectedWindowId = sourceWindow;
	inspect.selectedElementId = FlowElementID{.value = sourceIdentity.value};
	DevPreviewState preview{};
	preview.lastSelectedNodeKey = selectionKey;
	preview.pendingAutoFit = false;
	preview.camera.panX = 12;
	preview.camera.panY = 7;
	preview.camera.zoomScale = 1.5f;
	preview.sidecarFlags = tooling::DevOverlayModeFlags::BoxModel;
	const auto previewRenderer = std::make_shared<DevPreviewViewPortRenderer>();

	checked(app.pollEvents());
	checked(app.beginFrame(sourceWindow));
	auto& sourceUi = test::requireValue(app.ui(sourceWindow)).get();
	std::array<uint32_t, 3> commands{};
	Clay_ElementDeclaration root{};
	root.layout.sizing = {CLAY_SIZING_FIXED(300), CLAY_SIZING_FIXED(180)};
	root.layout.padding = {21, 21, 17, 17};
	const auto rootId = sourceUi.toClaySID("test.preview.outer");
	CLAY(rootId, root) {
		sourceUi.createElement(replaySourceElement, sourceIdentity)
			.setParameters(ReplaySourceElement::Parameters{&commands}).draw();
		Clay_ElementDeclaration unrelated{};
		unrelated.layout.sizing = {CLAY_SIZING_FIXED(40), CLAY_SIZING_FIXED(30)};
		unrelated.backgroundColor = {250, 12, 210, 255};
		const auto unrelatedId = sourceUi.toClaySID("test.preview.unrelated");
		CLAY(unrelatedId, unrelated) {}
	}
	checked(app.requestDevUiReplay(sourceWindow, selectionKey, commands, {21, 17, 96, 72}));
	checked(app.endFrame(sourceWindow));
	FLOWUI_CHECK(!app.devUiReplaySource(sourceWindow));
	checked(app.drawFrame(sourceWindow));
	const auto captured = app.devUiReplaySource(sourceWindow);
	FLOWUI_CHECK(captured && captured.publication->primitives.size() == 3);
	FLOWUI_CHECK(captured.publication->clipIntervals.size() >= 2);
	FLOWUI_CHECK(captured.sourceRootBounds.x == 21 && captured.sourceRootBounds.y == 17);

	const auto buildInspector = [&] {
		advanceFrame(app);
		checked(app.beginFrame(inspectorWindow));
		auto& ui = test::requireValue(app.ui(inspectorWindow)).get();
		const auto hostId = ui.toClaySID("test.preview.host");
		Clay_ElementDeclaration host{};
		host.layout.sizing = {CLAY_SIZING_FIXED(253), CLAY_SIZING_FIXED(187)};
		CLAY(hostId, host) {
			ui.createElement(previewCanvas, "canvas").setParameters({
				.inspect = {.app = &app, .interfaceState = &inspect},
				.preview = &preview, .viewportRenderer = previewRenderer}).draw();
		}
		checked(app.endFrame(inspectorWindow));
		return &ui;
	};
	buildInspector();
	auto& viewports = test::requireValue(app.viewPorts(inspectorWindow)).get();
	const auto* registry = ::FlowUi::detail::renderer::ViewportManagerAccess::registry(viewports);
	const auto prepared = std::ranges::find_if(registry->recordOrder, [](const auto* record) {
		return record->commonPacket.has_value();
	});
	FLOWUI_CHECK(prepared != registry->recordOrder.end());
	const auto& packet = (*prepared)->commonPacket->view();
#if defined(FLOWUI_TEST_RECORDING_RENDERER)
	FLOWUI_CHECK(packet.targetExtent == PixelExtent{320, 288});
#endif
	const auto& baseline = captured.publication->primitives;
	FLOWUI_CHECK(packet.primitives.size() > baseline.size());
	const auto replayed = packet.primitives.last(baseline.size());
	for (size_t index = 0; index < baseline.size(); ++index) {
		const auto& expected = baseline[index];
		const auto& actual = replayed[index];
		FLOWUI_CHECK(actual.kind == expected.kind && actual.colorRgba8 == expected.colorRgba8);
		FLOWUI_CHECK(near(actual.bounds.x, packet.targetExtent.width * .5f +
			(expected.bounds.x - captured.sourceRootBounds.x - preview.camera.panX) * 1.5f));
		FLOWUI_CHECK(near(actual.bounds.y, packet.targetExtent.height * .5f +
			(expected.bounds.y - captured.sourceRootBounds.y - preview.camera.panY) * 1.5f));
		FLOWUI_CHECK(near(actual.bounds.width, expected.bounds.width * 1.5f));
		FLOWUI_CHECK(near(actual.bounds.height, expected.bounds.height * 1.5f));
		for (size_t corner = 0; corner < actual.cornerRadii.size(); ++corner)
			FLOWUI_CHECK(near(actual.cornerRadii[corner], expected.cornerRadii[corner] * 1.5f));
	}
	checked(app.drawFrame(inspectorWindow));

#if FLOW_UI_DEV_CAPTURE_CLAY
	const auto* inspectorUi = buildInspector();
	std::vector<uint32_t> previewCommands{};
	for (const auto& node : inspectorUi->devTreeSnapshot().clay.nodes)
		previewCommands.emplace_back(node.clayId);
	FLOWUI_CHECK(!previewCommands.empty());
	checked(app.drawFrame(inspectorWindow));
	checked(app.requestDevUiReplay(inspectorWindow, selectionKey + 1, previewCommands, {0, 0, 253, 187}));
	buildInspector();
	checked(app.drawFrame(inspectorWindow));
	const auto composed = app.devUiReplaySource(inspectorWindow);
	FLOWUI_CHECK(composed);
	const auto& primitives = composed.publication->primitives;
	const auto image = std::ranges::find(primitives, render::PrimitiveKind::Image, &render::RenderPrimitive::kind);
	FLOWUI_CHECK(image != primitives.end());
	const auto sidecar = std::ranges::find(std::next(image), primitives.end(),
		0x2060AE27u, &render::RenderPrimitive::colorRgba8);
	FLOWUI_CHECK(sidecar != primitives.end() && sidecar->kind == render::PrimitiveKind::Shape);
	FLOWUI_CHECK(preview.presentedSurface.width > preview.canvasWidth &&
		preview.presentedSurface.height > preview.canvasHeight);
	const float scaleX = image->bounds.width / preview.presentedSurface.width * preview.camera.zoomScale;
	const float scaleY = image->bounds.height / preview.presentedSurface.height * preview.camera.zoomScale;
	FLOWUI_CHECK(near(sidecar->bounds.x,
		image->bounds.x + image->bounds.width * 0.5f - preview.camera.panX * scaleX));
	FLOWUI_CHECK(near(sidecar->bounds.y,
		image->bounds.y + image->bounds.height * 0.5f - preview.camera.panY * scaleY));
	FLOWUI_CHECK(near(sidecar->bounds.width, captured.sourceRootBounds.width * scaleX));
	FLOWUI_CHECK(near(sidecar->bounds.height, std::min(captured.sourceRootBounds.height * scaleY,
		image->bounds.y + image->bounds.height - sidecar->bounds.y)));
#if defined(FLOWUI_TEST_RECORDING_RENDERER)
	checked(app.requestDevUiReplay(inspectorWindow, 0u, {}, {}));
	struct SidecarCase {
		tooling::DevOverlayModeFlags mode;
		uint32_t color;
		float borderInHostUnits;
	};
	constexpr std::array sidecars{
		SidecarCase{tooling::DevOverlayModeFlags::Typography, 0xFFF2CC56u, 0},
		SidecarCase{tooling::DevOverlayModeFlags::TreeHierarchy, 0xFFC5D573u, 1},
		SidecarCase{tooling::DevOverlayModeFlags::ScissorAndClip, 0xFF5252E0u, 2},
		SidecarCase{tooling::DevOverlayModeFlags::RenderRunDiagnostics, 0x1200FF00u, 0},
		SidecarCase{tooling::DevOverlayModeFlags::RulersAndDistance, 0x80F2CC56u, 0},
	};
	for (const auto& testCase : sidecars) {
		preview.sidecarFlags = testCase.mode;
		buildInspector();
		checked(app.drawFrame(inspectorWindow));
		const auto traces = test::recording_resources::RendererService::activeService()->traces();
		const auto finalTrace = std::find_if(traces.rbegin(), traces.rend(), [&](const auto& trace) {
			return trace->window == inspectorWindow && !trace->offscreen;
		});
		FLOWUI_CHECK(finalTrace != traces.rend());
		const auto& finalPrimitives = (*finalTrace)->primitives;
		const auto imagePrimitive = std::ranges::find(finalPrimitives, render::PrimitiveKind::Image,
			&render::RenderPrimitive::kind);
		FLOWUI_CHECK(imagePrimitive != finalPrimitives.end());
		const auto overlay = std::ranges::find(std::next(imagePrimitive), finalPrimitives.end(),
			testCase.color, &render::RenderPrimitive::colorRgba8);
		FLOWUI_CHECK(overlay != finalPrimitives.end() && overlay->kind == render::PrimitiveKind::Shape);
		FLOWUI_CHECK(overlay->border == (testCase.borderInHostUnits > 0));
		FLOWUI_CHECK(near(overlay->borderWidths[0], testCase.borderInHostUnits * 1.25f));
		FLOWUI_CHECK(near(overlay->borderWidths[1], testCase.borderInHostUnits * 1.5f));
		if (testCase.mode == tooling::DevOverlayModeFlags::Typography)
			FLOWUI_CHECK(near(overlay->bounds.height, 1.5f));
		for (const auto& otherCase : sidecars)
			if (otherCase.mode != testCase.mode)
				FLOWUI_CHECK(std::ranges::none_of(std::next(imagePrimitive), finalPrimitives.end(),
					[&](const auto& primitive) {
						return primitive.kind == render::PrimitiveKind::Shape &&
							primitive.colorRgba8 == otherCase.color &&
							primitive.border == (otherCase.borderInHostUnits > 0);
					}));
	}
#endif
#endif
	checked(app.destroyWindow(sourceWindow));
	FLOWUI_CHECK(captured.publication->primitives.size() == 3);
}

#if FLOW_UI_DEV_CAPTURE_CLAY
void verifyRawClaySelectionAndClear() {
	AppConfig configuration{};
	configuration.window.title = "Common viewport raw Clay preview";
	configuration.window.width = 480;
	configuration.window.height = 320;
	auto app = test::requireValue(makeApplication(configuration));
	const auto inspectorWindow = app.mainWindowId();
	const auto sourceWindow = test::requireValue(app.createWindowLikeMain());
	const auto replacementWindow = test::requireValue(app.createWindowLikeMain());
	const auto drawSource = [&](WindowId window, Clay_Color rootFill) {
		advanceFrame(app);
		checked(app.beginFrame(window));
		auto& ui = test::requireValue(app.ui(window)).get();
		Clay_ElementDeclaration group{};
		group.layout.sizing = {CLAY_SIZING_FIXED(210), CLAY_SIZING_FIXED(110)};
		Clay_ElementDeclaration node{};
		node.layout.sizing = {CLAY_SIZING_FIXED(52), CLAY_SIZING_FIXED(34)};
		const auto selectedId = ui.toClaySID("test.preview.raw.selected");
		CLAY(ui.toClaySID("test.preview.raw.container"), group) {
			node.backgroundColor = rootFill;
			CLAY(selectedId, node) {
				node.backgroundColor = {33, 155, 64, 210};
				CLAY(ui.toClaySID("test.preview.raw.child"), node) {}
			}
			node.backgroundColor = {250, 12, 210, 255};
			CLAY(ui.toClaySID("test.preview.raw.sibling"), node) {}
		}
		checked(app.endFrame(window));
		checked(app.drawFrame(window));
		return selectedId.id;
	};
	const Clay_Color originalFill{17, 44, 80, 255};
	const Clay_Color replacementFill{80, 44, 17, 255};
	const auto selectedId = drawSource(sourceWindow, originalFill);
	FLOWUI_CHECK(drawSource(replacementWindow, replacementFill) == selectedId);
	const auto& snapshot = test::requireValue(app.ui(sourceWindow)).get().devTreeSnapshot();
	const auto selected = std::ranges::find(snapshot.clay.nodes, selectedId, &tooling::DevClayNode::clayId);
	FLOWUI_CHECK(selected != snapshot.clay.nodes.end() && selected->directFlowOwner == tooling::InvalidFlowNode);
	const auto selectedIndex = static_cast<uint32_t>(selected - snapshot.clay.nodes.begin());
	DevInterfaceState inspect{};
	inspect.selectedWindowId = sourceWindow;
	inspect.inspectSelectedNodeKind = kDevInterfaceClayNodeKind;
	inspect.inspectSelectedNodeKey = stableNodeKey(
		(static_cast<uint64_t>(selected->rootIndex) << 32u) | selectedIndex, selectedId);
	static constexpr DevPreview previewElement{};
	const auto buildInspector = [&] {
		advanceFrame(app);
		checked(app.beginFrame(inspectorWindow));
		auto& ui = test::requireValue(app.ui(inspectorWindow)).get();
		ui.createElement(previewElement, Global<previewElement>("test.viewport-preview.raw"))
			.setParameters({.app = &app, .interfaceState = &inspect}).draw();
		checked(app.endFrame(inspectorWindow));
		auto& viewports = test::requireValue(app.viewPorts(inspectorWindow)).get();
		const auto* registry = ::FlowUi::detail::renderer::ViewportManagerAccess::registry(viewports);
		const auto prepared = std::ranges::find_if(registry->recordOrder, [](const auto* record) {
			return record->commonPacket.has_value();
		});
		FLOWUI_CHECK(prepared != registry->recordOrder.end());
		return (*prepared)->commonPacket->view().primitives;
	};
	buildInspector();
	checked(app.drawFrame(inspectorWindow));
	drawSource(sourceWindow, originalFill);
	const auto captured = app.devUiReplaySource(sourceWindow);
	FLOWUI_CHECK(captured && captured.publication->primitives.size() == 2);
	FLOWUI_CHECK(captured.publication->primitives.front().colorRgba8 == 0xFF502C11u);
	FLOWUI_CHECK(captured.publication->primitives.back().colorRgba8 == 0xD2409B21u);
	const auto hasReplay = [](const auto& primitive) {
		return primitive.colorRgba8 == 0xFF502C11u || primitive.colorRgba8 == 0xD2409B21u;
	};
	FLOWUI_CHECK(std::ranges::count_if(buildInspector(), hasReplay) == 2);
	checked(app.drawFrame(inspectorWindow));

	inspect.selectedWindowId = replacementWindow;
	FLOWUI_CHECK(std::ranges::none_of(buildInspector(), hasReplay));
	FLOWUI_CHECK(!app.devUiReplaySource(sourceWindow));
	checked(app.drawFrame(inspectorWindow));
	drawSource(sourceWindow, originalFill);
	FLOWUI_CHECK(!app.devUiReplaySource(sourceWindow));
	drawSource(replacementWindow, replacementFill);
	const auto replacement = app.devUiReplaySource(replacementWindow);
	FLOWUI_CHECK(replacement && replacement.requestKey == captured.requestKey);
	FLOWUI_CHECK(replacement.publication->primitives.front().colorRgba8 == 0xFF112C50u);
	const auto hasReplacement = [](const auto& primitive) {
		return primitive.colorRgba8 == 0xFF112C50u;
	};
	FLOWUI_CHECK(std::ranges::count_if(buildInspector(), hasReplacement) == 1);
	checked(app.drawFrame(inspectorWindow));

	inspect.inspectSelectedNodeKind = 0u;
	inspect.inspectSelectedNodeKey = 0u;
	const auto cleared = buildInspector();
	FLOWUI_CHECK(std::ranges::none_of(cleared, hasReplay));
	FLOWUI_CHECK(std::ranges::none_of(cleared, hasReplacement));
	FLOWUI_CHECK(!app.devUiReplaySource(replacementWindow));
	checked(app.drawFrame(inspectorWindow));
	checked(app.destroyWindow(sourceWindow));
	checked(app.destroyWindow(replacementWindow));
	FLOWUI_CHECK(captured.publication->primitives.front().colorRgba8 == 0xFF502C11u);
}
#endif

#if defined(FLOWUI_TEST_RECORDING_RENDERER)
void verifyPreviewCameraInput() {
	AppConfig configuration{};
	configuration.window.width = 480;
	configuration.window.height = 320;
	auto app = test::requireValue(makeApplication(configuration));
	auto* host = static_cast<test::recording_resources::RecordingWindowState*>(
		test::requireValue(app.nativeWindowHandle()));
	DevPreviewState preview{};
	preview.pendingAutoFit = false;
	preview.activeTool = DevPreviewToolMode::Ruler;
	const auto previewRenderer = std::make_shared<DevPreviewViewPortRenderer>();
	const auto draw = [&](float width) {
		advanceFrame(app);
		checked(app.beginFrame());
		auto& ui = test::requireValue(app.ui()).get();
		Clay_ElementDeclaration container{};
		container.layout.sizing = {CLAY_SIZING_FIXED(width), CLAY_SIZING_FIXED(187)};
		CLAY(ui.toClaySID("test.preview.camera.host"), container) {
			ui.createElement(previewCanvas, Global<previewCanvas>("test.preview.camera.canvas"))
				.setParameters({.inspect = {.app = &app}, .preview = &preview,
					.viewportRenderer = previewRenderer}).draw();
		}
		checked(app.endFrame());
		checked(app.drawFrame());
	};
	const auto move = [&](float x, float y) {
		checked(host->queueInputForTest(PointerMoveEvent{.x = x, .y = y}));
	};
	const auto button = [&](bool pressed) {
		checked(host->queueInputForTest(PointerButtonEvent{.pressed = pressed}));
	};
	const auto worldAt = [&](float x, float y) {
		return Point2D{
			preview.camera.panX + (x / preview.canvasWidth - 0.5f) *
				preview.presentedSurface.width / preview.camera.zoomScale,
			preview.camera.panY + (y / preview.canvasHeight - 0.5f) *
				preview.presentedSurface.height / preview.camera.zoomScale};
	};
	constexpr float normalWidth = 253;
	constexpr float resizedWidth = 311;
	draw(normalWidth);
	draw(normalWidth);
	FLOWUI_CHECK(preview.presentedSurface == PixelExtent{256, 192});
	const auto pointA = worldAt(70, 50);
	move(70, 50);
	button(true);
	move(74, 56);
	draw(normalWidth);
	draw(normalWidth);
	FLOWUI_CHECK(preview.ruler.pointAValid && !preview.ruler.pointBValid);
	FLOWUI_CHECK(near(preview.ruler.pointAX, pointA.x) && near(preview.ruler.pointAY, pointA.y));
	button(false);
	draw(resizedWidth);
	draw(resizedWidth);
	FLOWUI_CHECK(preview.presentedSurface == PixelExtent{312, 192});
	const auto pointB = worldAt(219, 118);
	move(219, 118);
	button(true);
	draw(resizedWidth);
	draw(resizedWidth);
	FLOWUI_CHECK(preview.ruler.pointBValid);
	FLOWUI_CHECK(near(preview.ruler.pointBX, pointB.x) && near(preview.ruler.pointBY, pointB.y));
	button(false);
	draw(resizedWidth);

	const auto anchored = worldAt(219, 118);
	checked(host->queueInputForTest(ScrollInputEvent{.y = 1}));
	draw(resizedWidth);
	FLOWUI_CHECK(preview.camera.zoomScale > 1);
	const auto afterZoom = worldAt(219, 118);
	FLOWUI_CHECK(near(afterZoom.x, anchored.x) && near(afterZoom.y, anchored.y));

	preview.activeTool = DevPreviewToolMode::PanInspect;
	const auto panStart = worldAt(100, 90);
	move(100, 90);
	button(true);
	draw(resizedWidth);
	draw(resizedWidth);
	FLOWUI_CHECK(preview.isDraggingPan);
	move(128, 104);
	draw(resizedWidth);
	const auto atDraggedPointer = worldAt(128, 104);
	FLOWUI_CHECK(near(atDraggedPointer.x, panStart.x) && near(atDraggedPointer.y, panStart.y));
	button(false);
	draw(resizedWidth);
	FLOWUI_CHECK(!preview.isDraggingPan);
}
#endif
} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("preview translates an accepted clipped subtree and composes its UI sidecar",
			   verifyPreviewTranslationAndLayering);
#if FLOW_UI_DEV_CAPTURE_CLAY
	runner.run("preview replays a raw Clay subtree and clears the retained selection",
			   verifyRawClaySelectionAndClear);
#endif
#if defined(FLOWUI_TEST_RECORDING_RENDERER)
	runner.run("preview preserves ruler, wheel and drag coordinates across a quantized resize",
			   verifyPreviewCameraInput);
#endif
	return runner.finish();
}
