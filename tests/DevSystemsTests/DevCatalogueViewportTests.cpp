#include "../TestHarness.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "FlowUi/Public/Core/application/App.hpp"
#ifndef FLOWUI_TEST_TYPED_COMMON_VIEWPORT
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#endif
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#include "devSystems/devTooling/DevTooling.hpp"
#include <algorithm>
#include <array>
#include <cassert>
#ifdef FLOWUI_TEST_TYPED_COMMON_VIEWPORT
#include <chrono>
#include <optional>
#include <thread>
#endif

namespace {
constexpr std::string_view viewport_key = "catalogue-test/natural-output";
using TypedViewport = FlowUi::CommonViewportHandle<std::monostate>;

[[nodiscard]] FlowUi::DevViewportInfo observation(const FlowUi::App& app, FlowUi::WindowId window) {
	const auto entries = ::FlowUi::test::requireValue(app.devViewportSnapshot(window));
	const auto found = std::ranges::find(entries, viewport_key, &FlowUi::DevViewportInfo::key);
	assert(found != entries.end());
	return *found;
}

void build(FlowUi::App& app, FlowUi::WindowId window, bool source,
		   const FlowUi::DevViewportInfo* immutable = nullptr, TypedViewport typedViewport = {},
		   FlowUi::LogicalExtent2D sourceExtent = {64, 48}) {
	auto& ui = ::FlowUi::test::requireValue(app.ui(window)).get();
	Clay_ElementDeclaration root{};
	root.layout.sizing = {CLAY_SIZING_GROW(0), CLAY_SIZING_GROW(0)};
	CLAY(ui.toClaySID("catalogue-capture-test"), root) {
		if (source) {
			Clay_ElementDeclaration image{};
			image.layout.sizing = {CLAY_SIZING_FIXED(sourceExtent.width), CLAY_SIZING_FIXED(sourceExtent.height)};
			const auto imageId = ui.toClaySID("natural-source");
			if (typedViewport)
				image.image.imageData = ::FlowUi::test::requireValue(ui.imageData(typedViewport, imageId));
			else
				image.image.imageData = ui.imageData(::FlowUi::test::requireValue(
					::FlowUi::test::requireValue(app.viewPorts(window))
						.get()
						.getTexture(FlowUi::ResourceKey::fromName(viewport_key))));
			CLAY(imageId, image) {}
		}
		if (immutable) {
			Clay_ElementDeclaration image{};
			image.layout.sizing = {CLAY_SIZING_FIXED(128), CLAY_SIZING_FIXED(96)};
			image.image.imageData = ui.imageData(FlowUi::TextureRef{
				.handle = immutable->capture_texture,
				.sourceWidth = static_cast<int32_t>(immutable->captured_width),
				.sourceHeight = static_cast<int32_t>(immutable->captured_height)});
			CLAY(ui.toClaySID("immutable-observation"), image) {}
		}
	}
}

void render(FlowUi::App& app, FlowUi::WindowId window, bool source = false,
			const FlowUi::DevViewportInfo* immutable = nullptr, TypedViewport typedViewport = {},
			FlowUi::LogicalExtent2D sourceExtent = {64, 48}) {
	assert(window == app.mainWindowId() ? app.beginFrame() : app.beginFrame(window));
	build(app, window, source, immutable, typedViewport, sourceExtent);
	assert(app.endFrame(window));
	assert(app.drawFrame(window));
}

[[nodiscard]] FlowUi::DevViewportInfo wait_for_copy(FlowUi::App& app,
													FlowUi::WindowId source_window,
													FlowUi::TextureHandle previous = {}) {
	auto latest = observation(app, source_window);
	for (unsigned frame = 0; frame < 16; ++frame) {
		render(app, app.mainWindowId());
		render(app, source_window);
		latest = observation(app, source_window);
		if (latest.capture_texture && latest.capture_texture != previous)
			return latest;
	}
	assert(latest.capture_texture && latest.capture_texture != previous);
	return latest;
}

void verify_natural_render_copy_and_retention() {
	using namespace FlowUi;
	unsigned render_callbacks = 0;
	AppConfig configuration;
	configuration.window.title = "Catalogue immutable viewport verification";
	configuration.window.width = 320;
	configuration.window.height = 240;
	auto app = ::FlowUi::test::requireValue(makeApplication(configuration));
	WindowConfigOverrides overrides;
	overrides.title = "Catalogue source viewport";
	overrides.width = 300;
	overrides.height = 200;
	const auto created_window = app.createWindow(overrides);
	assert(created_window);
	const auto source_window = *created_window;
	TypedViewport typedViewport{};
#ifdef FLOWUI_TEST_TYPED_COMMON_VIEWPORT
	auto prepare = [&](ViewportContext& context, const std::monostate&) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		++render_callbacks;
		if (!context.surfaceExtent().drawable() || context.occurrences().size() != 1)
			return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
		return std::array<ViewportPrimitive, 1>{ViewportSolid{
			.placement = {.bounds = {3, 5, 17, 7}, .space = ViewportSpace::SurfacePixels}}};
	};
	auto& viewports = ::FlowUi::test::requireValue(app.viewPorts(source_window)).get();
	typedViewport = ::FlowUi::test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(prepare)>{
			.key = ResourceKey::fromName(viewport_key), .render = prepare}));
#else
	auto& viewports = ::FlowUi::test::requireValue(app.viewPorts(source_window)).get();
	assert(FlowUi::vulkan::createNativeViewport(viewports, ResourceKey::fromName(viewport_key), {}, {},
		[&](const FlowUi::vulkan::InPassContext&) noexcept -> Status {
			++render_callbacks;
			return {};
		}));
#endif
	auto* viewport = ::FlowUi::test::requireValue(
		::FlowUi::test::requireValue(app.viewPorts(source_window))
										 .get()
										 .getViewPort(FlowUi::ResourceKey::fromName(viewport_key)));
	assert(viewport);
	assert(viewport->setClearColor(.9f, .1f, .1f, 1));
	const auto registered = observation(app, source_window);
	assert(registered.has_callback && registered.capture_supported && !registered.capture_texture);
	assert(app.request_dev_viewport_capture(source_window, ResourceKey::fromName(viewport_key)));
	assert(app.request_dev_viewport_capture(source_window, ResourceKey::fromName(viewport_key)));
	for (unsigned frame = 0; frame < 3; ++frame) {
		render(app, app.mainWindowId());
		render(app, source_window);
		const auto waiting = observation(app, source_window);
		assert(waiting.capture_pending && !waiting.capture_texture);
		assert(waiting.width == registered.width && waiting.height == registered.height);
		assert(render_callbacks == 0);
	}
	render(app, app.mainWindowId());
	assert(app.beginFrame(source_window));
	build(app, source_window, true, nullptr, typedViewport);
	assert(app.endFrame(source_window));
	assert(!observation(app, source_window).capture_texture);
	assert(render_callbacks == (typedViewport ? 1u : 0u));
	assert(app.drawFrame(source_window));
	assert(render_callbacks == 1);
	auto frozen = wait_for_copy(app, source_window);
	assert(frozen.captured_frame && frozen.captured_submission);
	assert(frozen.captured_generation == frozen.generation);
	assert(frozen.captured_width == frozen.width && frozen.captured_height == frozen.height);
	const auto frozen_backend_texture = frozen.capture_texture;
	const auto retained =
		app.retain_dev_viewport_capture(
		source_window, ResourceKey::fromName(viewport_key), frozen_backend_texture);
	assert(retained && *retained != frozen_backend_texture);
	frozen.capture_texture = *retained;
	const std::array frozen_textures{frozen.capture_texture};
	auto lease = ::FlowUi::test::requireValue(app.devTooling()).get().catalogues().acquireInspectionLease(frozen_textures);
	assert(lease.resourceCount() == 1);
	for (unsigned frame = 0; frame < 3; ++frame) {
		render(app, app.mainWindowId(), false, &frozen);
		render(app, source_window);
		assert(render_callbacks == 1);
		assert(observation(app, source_window).capture_texture == frozen_backend_texture);
	}
	assert(app.request_dev_viewport_capture(source_window, ResourceKey::fromName(viewport_key)));
	assert(viewport->setClearColor(.1f, .2f, .9f, 1));
	render(app, app.mainWindowId(), false, &frozen);
	render(app, source_window, true, nullptr, typedViewport,
		   typedViewport ? LogicalExtent2D{112, 72} : LogicalExtent2D{64, 48});
	assert(render_callbacks == 2);
	const auto newer = wait_for_copy(app, source_window, frozen_backend_texture);
	assert(newer.capture_texture != frozen_backend_texture);
	assert(newer.captured_frame > frozen.captured_frame);
	assert(newer.captured_submission > frozen.captured_submission);
	if (typedViewport) {
		assert(newer.width > frozen.width && newer.height > frozen.height);
		assert(newer.captured_generation != frozen.captured_generation);
	} else {
		assert(newer.width == frozen.width && newer.height == frozen.height);
	}
	render(app, app.mainWindowId(), false, &frozen);
	assert(render_callbacks == 2);

	// A release between preparation and submission must keep the recorded copy alive.
	app.release_dev_viewport_capture(source_window, ResourceKey::fromName(viewport_key));
	assert(app.request_dev_viewport_capture(source_window, ResourceKey::fromName(viewport_key)));
	render(app, app.mainWindowId(), false, &frozen);
	assert(app.beginFrame(source_window));
	build(app, source_window, true, nullptr, typedViewport);
	assert(app.endFrame(source_window));
	app.release_dev_viewport_capture(source_window, ResourceKey::fromName(viewport_key));
	assert(app.drawFrame(source_window));
	for (unsigned frame = 0; frame < 8; ++frame) {
		render(app, app.mainWindowId(), false, &frozen);
		render(app, source_window);
	}
	assert(render_callbacks == 3);
	assert(!observation(app, source_window).capture_texture);
	const auto removed = ::FlowUi::test::requireValue(app.viewPorts(source_window))
							 .get()
							 .remove(FlowUi::ResourceKey::fromName(viewport_key));
	assert(removed && *removed);
	assert(::FlowUi::test::requireValue(app.devViewportSnapshot(source_window)).empty());
#ifdef FLOWUI_TEST_TYPED_COMMON_VIEWPORT
	const auto replacement = ::FlowUi::test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<std::monostate, decltype(prepare)>{
			.key = ResourceKey::fromName(viewport_key), .render = prepare}));
	assert(replacement.imageSource().producer != typedViewport.imageSource().producer);
	render(app, source_window, true, nullptr, replacement);
	assert(render_callbacks == 4);
	assert(observation(app, source_window).capture_texture != frozen_backend_texture);
#endif
	render(app, app.mainWindowId(), false, &frozen);
	assert(app.destroyWindow(source_window));
	const auto destroyedSnapshot = app.devViewportSnapshot(source_window);
	assert(!destroyedSnapshot && destroyedSnapshot.error().code == ErrorCode::InvalidWindowId);
	assert(!app.request_dev_viewport_capture(source_window, ResourceKey::fromName(viewport_key)));
	app.release_dev_viewport_capture(source_window, ResourceKey::fromName(viewport_key));
	auto surviving_binding = ::FlowUi::test::requireValue(app.devTooling()).get().catalogues().acquireInspectionLease(frozen_textures);
	assert(surviving_binding.resourceCount() == 1);
	surviving_binding = {};
	// The AppShared immutable copy remains sampleable after both source identities disappear.
	for (unsigned frame = 0; frame < 4; ++frame)
		render(app, app.mainWindowId(), false, &frozen);
	assert(render_callbacks == (typedViewport ? 4u : 3u));
	lease = {};
	assert(app.release_dev_viewport_capture_texture(frozen.capture_texture));
}

#ifdef FLOWUI_TEST_TYPED_COMMON_VIEWPORT
void verify_typed_hidden_production() {
	using namespace FlowUi;
	AppConfig configuration;
	configuration.window.title = "Typed hidden viewport verification";
	configuration.window.width = 160;
	configuration.window.height = 120;
	auto app = ::FlowUi::test::requireValue(makeApplication(configuration));
	auto& viewports = ::FlowUi::test::requireValue(app.viewPorts()).get();
	std::array<int, 4> observedPayloads{};
	size_t callbacks = 0;
	auto renderSource = [&](ViewportContext& context, const int& payload) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		if (callbacks >= observedPayloads.size() || context.surfaceExtent() != PixelExtent{40, 24} ||
			!context.occurrences().empty() || !context.pointers().empty() || !context.pointerEvents().empty())
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPrepare));
		observedPayloads[callbacks++] = payload;
		return std::array<ViewportPrimitive, 1>{ViewportSolid{
			.placement = {.bounds = {3, 5, 17, 7}, .space = ViewportSpace::SurfacePixels}}};
	};
	const auto source = ::FlowUi::test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<int, decltype(renderSource)>{
			.settings = {.fixedPixelExtent = {40, 24}, .sizingPolicy = ViewportSizingPolicy::FixedPixels},
			.key = "catalogue-test/hidden-source", .render = renderSource}));
	const std::array inputs{source.imageSource()};
	auto renderRoot = [&](ViewportContext& context, const int& payload) noexcept
		-> Result<std::array<ViewportPrimitive, 1>> {
		if (callbacks >= observedPayloads.size() || !context.occurrences().empty() ||
			!context.pointers().empty() || !context.pointerEvents().empty() ||
			context.surfaceExtent() != PixelExtent{payload == 12 ? 80u : 96u, 48})
			return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPrepare));
		observedPayloads[callbacks++] = payload;
		const auto sampled = context.resources().useViewport(source.imageSource());
		if (!sampled)
			return unexpectedError(sampled.error());
		return std::array<ViewportPrimitive, 1>{ViewportTexturedSolid{
			.image = *sampled, .placement = {.bounds = {0, 0, 40, 24}, .space = ViewportSpace::SurfacePixels}}};
	};
	const auto root = ::FlowUi::test::requireValue(viewports.registerCommon(
		CommonViewportDefinition<int, decltype(renderRoot)>{
			.settings = {.inputs = {inputs}}, .key = "catalogue-test/hidden-root", .render = renderRoot}));
	const auto incomplete = viewports.requestProduction(root, 12, {80, 48});
	assert(!incomplete && incomplete.error().code == ErrorCode::ViewportPayloadMissing);
	const auto submit = [&](int sourcePayload, int rootPayload, PixelExtent extent) {
		auto request = ::FlowUi::test::requireValue(viewports.productionRequest());
		assert(request.bind(source, sourcePayload));
		const auto binding = ::FlowUi::test::requireValue(request.bind(root, rootPayload));
		return ::FlowUi::test::requireValue(request.submit(binding, extent));
	};
	assert(app.minimize_window(app.mainWindowId()));
	const std::array tickets{submit(11, 12, {80, 48}), submit(21, 22, {96, 48})};
	for (const auto ticket : tickets)
		assert(::FlowUi::test::requireValue(viewports.pollProduction(ticket)).state == ViewportProductionState::Pending);
	assert(callbacks == 0);

	std::array<ViewportProductionSnapshot, tickets.size()> snapshots{};
	std::array<std::optional<ViewportProductionSnapshot>, tickets.size()> accepted{};
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
	while (std::chrono::steady_clock::now() < deadline) {
		assert(app.pollEvents());
		for (size_t ticketIndex = 0; ticketIndex < tickets.size(); ++ticketIndex) {
			auto& snapshot = snapshots[ticketIndex];
			snapshot = ::FlowUi::test::requireValue(viewports.pollProduction(tickets[ticketIndex]));
			assert(snapshot.state != ViewportProductionState::Failed && snapshot.state != ViewportProductionState::Canceled);
			if (snapshot.state == ViewportProductionState::Accepted)
				accepted[ticketIndex] = snapshot;
		}
		if (std::ranges::all_of(snapshots, [](const auto& snapshot) {
				return snapshot.state == ViewportProductionState::Completed;
			}))
			break;
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	assert(callbacks == observedPayloads.size() && (observedPayloads == std::array{11, 12, 21, 22}));
	assert(snapshots[0].submissionSerial < snapshots[1].submissionSerial);
	for (size_t ticketIndex = 0; ticketIndex < tickets.size(); ++ticketIndex) {
		const auto& snapshot = snapshots[ticketIndex];
		assert(snapshot.state == ViewportProductionState::Completed && snapshot.source.producer == root.imageSource().producer);
		assert(snapshot.frameEpoch != 0 && snapshot.contentRevision != 0 && snapshot.targetGeneration != 0);
		assert((snapshot.extent == PixelExtent{ticketIndex == 0 ? 80u : 96u, 48}));
		if (accepted[ticketIndex])
			assert(accepted[ticketIndex]->submissionSerial == snapshot.submissionSerial &&
				accepted[ticketIndex]->contentRevision == snapshot.contentRevision);
		assert(viewports.releaseProduction(tickets[ticketIndex]));
	}
}
#endif
} // namespace

int main() {
	verify_natural_render_copy_and_retention();
#ifdef FLOWUI_TEST_TYPED_COMMON_VIEWPORT
	verify_typed_hidden_production();
#endif
}
