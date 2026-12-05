#include "FlowUi/Private/Core/renderPreparation/CommonViewportCompiler.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"
#include "TestHarness.hpp"

#include <array>
#if FLOW_UI_DEV_MODE
#include "FlowUi/Private/Core/managers/fonts/FontCatalogController.hpp"
#include "devSystems/devTooling/overlay/DevOverlayService.hpp"
#include <deque>
#endif
#include <cmath>
#include <limits>
#include <memory>
#include <vector>

namespace {
using namespace FlowUi;
namespace renderer = FlowUi::detail::renderer;
namespace render = FlowUi::detail::render;
static_assert(!std::is_aggregate_v<ViewportImageUse> && !std::is_aggregate_v<ViewportFontUse> &&
			  !std::is_aggregate_v<ViewportGlyphUse>);
static_assert(!std::is_constructible_v<ViewportImageUse, TextureRef, uint64_t>);
static_assert(!std::is_constructible_v<ViewportFontUse, uint64_t, uint64_t, FontId>);
static_assert(!std::is_constructible_v<ViewportGlyphUse, PositionedGlyphRun, uint64_t>);
static_assert(
	!std::is_assignable_v<decltype(std::declval<ViewportImageUse&>().texture()), TextureRef>);

struct Resolver {
	renderer::CommonViewportCompiler* compiler = nullptr;
	std::array<TextureHandle, 16> retained{};
	size_t retainedCount = 0;
	[[nodiscard]] renderer::CommonViewportResolvers bindings() noexcept {
		return {.state = this,
				.texture = [](void* state,
							  const TextureRef& reference) noexcept -> Result<ViewportImageUse> {
					auto& resolver = *static_cast<Resolver*>(state);
					if (!reference.handle)
						return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid,
														 ErrorSite::ViewportConfigure));
					if (resolver.retainedCount < resolver.retained.size())
						resolver.retained[resolver.retainedCount++] = reference.handle;
					return renderer::CommonViewportAccess::imageUse(
						reference, resolver.compiler->attemptIdentity());
				}};
	}
};

[[nodiscard]] Result<render::RenderPacket>
prepare(renderer::CommonViewportCompiler& compiler, renderer::OwnedCommonViewportCallback& callback,
		renderer::CommonViewportResolvers resolvers = {},
		ViewportMetrics metrics = {.pixelExtent = {200, 100}}) {
	const auto finalized = compiler.prepare(callback, metrics, resolvers, 1, MainWindowId, 1, 1);
	if (!finalized)
		return unexpectedError(finalized.error());
	return finalized->view();
}

void geometryOwnershipAndUnits() {
	renderer::CommonViewportCompiler compiler{32, 8};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[owned = std::make_unique<int>(7)](CommonViewportContext& context) noexcept -> Status {
			std::array<ViewportCommand, 1> commands{ViewportRectangle{
				.bounds = {5, 5, 10, 10}, .cornerRadii = {2, 2, 2, 2}, .colorRgba8 = 0xff0000ffu}};
			const auto result = context.draw(commands);
			std::get<ViewportRectangle>(commands[0]).bounds.x = static_cast<float>(*owned * 100);
			return result;
		});
	const auto packet = FlowUi::test::requireValue(
		prepare(compiler, callback, {}, {.logicalExtent = {100, 50}, .pixelExtent = {200, 100}}));
	FLOWUI_CHECK(packet.primitives.size() == 1);
	FLOWUI_CHECK(packet.primitives[0].bounds.x == 10);
	FLOWUI_CHECK(packet.primitives[0].bounds.y == 10);
	FLOWUI_CHECK(packet.primitives[0].bounds.width == 20);
	FLOWUI_CHECK(packet.primitives[0].bounds.height == 20);
	FLOWUI_CHECK(packet.primitives[0].cornerRadii[0] == 4);
	FLOWUI_CHECK(packet.primitives[0].colorRgba8 == 0xff0000ffu);
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(packet.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(packet, validationIndices));
}

void painterOrderAndFrozenClips() {
	renderer::CommonViewportCompiler compiler{32, 8};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const std::array<ViewportCommand, 4> first{
				ViewportPushClip{{5, 6, 20, 30}},
				ViewportRectangle{.bounds = {1, 2, 3, 4}, .colorRgba8 = 0xff0000ffu},
				ViewportPopClip{}, ViewportPushTransform{{.xx = 1, .yy = 1, .tx = 10, .ty = 20}}};
			const auto appended = context.draw(first);
			if (!appended)
				return appended;
			const std::array<ViewportCommand, 2> second{
				ViewportRectangle{.bounds = {1, 2, 3, 4}, .colorRgba8 = 0xff00ff00u},
				ViewportPopTransform{}};
			return context.draw(second);
		});
	const auto packet = FlowUi::test::requireValue(prepare(compiler, callback));
	FLOWUI_CHECK(packet.primitives.size() == 2);
	FLOWUI_CHECK(packet.primitives[0].colorRgba8 == 0xff0000ffu);
	FLOWUI_CHECK(packet.primitives[1].colorRgba8 == 0xff00ff00u);
	FLOWUI_CHECK(packet.clipIntervals[0].clip.x == 5);
	FLOWUI_CHECK(packet.clipIntervals[1].clip.x == 0);
	FLOWUI_CHECK(packet.primitives[1].bounds.x == 11);
	FLOWUI_CHECK(packet.primitives[1].bounds.y == 22);
}

void latchedFailuresAndNoPartialPublication() {
	renderer::CommonViewportCompiler compiler{1, 1};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const std::array<ViewportCommand, 2> commands{
				ViewportRectangle{.bounds = {0, 0, 1, 1}},
				ViewportRectangle{.bounds = {2, 2, 1, 1}}};
			static_cast<void>(context.draw(commands));
			return {};
		});
	FLOWUI_CHECK(!prepare(compiler, callback));
	auto resourceFailure = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			static_cast<void>(context.resources().useTexture({}));
			return {};
		});
	FLOWUI_CHECK(!prepare(compiler, resourceFailure));
	renderer::OwnedCommonViewportCallback clear{};
	const auto empty = FlowUi::test::requireValue(prepare(compiler, clear));
	FLOWUI_CHECK(empty.primitives.empty());
	FLOWUI_CHECK(empty.resources.empty());
}

void attemptScopedResources() {
	renderer::CommonViewportCompiler compiler{8, 2};
	Resolver resolver{&compiler};
	ViewportImageUse captured{};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[&captured](CommonViewportContext& context) noexcept -> Status {
			const auto image = context.resources().useTexture(TextureRef{.handle = {1, 1}});
			if (!image)
				return unexpectedError(image.error());
			captured = *image;
			const std::array<ViewportCommand, 1> commands{
				ViewportImage{.image = *image, .bounds = {0, 0, 10, 10}}};
			return context.draw(commands);
		});
	const auto packet =
		FlowUi::test::requireValue(prepare(compiler, callback, resolver.bindings()));
	FLOWUI_CHECK(packet.resources[0].texture == TextureHandle(1, 1));
	auto stale = renderer::OwnedCommonViewportCallback::create(
		[captured](CommonViewportContext& context) noexcept -> Status {
			const std::array<ViewportCommand, 1> commands{
				ViewportImage{.image = captured, .bounds = {0, 0, 10, 10}}};
			return context.draw(commands);
		});
	FLOWUI_CHECK(!prepare(compiler, stale, resolver.bindings()));
}

void axisAlignedBordersAndClips() {
	renderer::CommonViewportCompiler compiler{8, 4};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const std::array<ViewportCommand, 5> commands{
				ViewportPushTransform{{.xx = 2, .yy = 3, .tx = 10, .ty = 5}},
				ViewportPushClip{{10, 10, 30, 20}},
				ViewportRectangle{
					.bounds = {10, 10, 30, 20}, .borderWidths = {2, 3, 4, 5}, .border = true},
				ViewportPopClip{}, ViewportPopTransform{}};
			return context.draw(commands);
		});
	const auto packet = FlowUi::test::requireValue(prepare(compiler, callback));
	FLOWUI_CHECK(packet.primitives.size() == 1);
	FLOWUI_CHECK(packet.primitives[0].bounds.x == 30);
	FLOWUI_CHECK(packet.primitives[0].bounds.y == 35);
	FLOWUI_CHECK(packet.primitives[0].bounds.width == 60);
	FLOWUI_CHECK(packet.primitives[0].bounds.height == 60);
	FLOWUI_CHECK((packet.primitives[0].borderWidths == std::array<float, 4>{4, 9, 8, 15}));
	FLOWUI_CHECK(packet.clipIntervals[0].clip.x == 30);
	FLOWUI_CHECK(packet.clipIntervals[0].clip.y == 35);
	FLOWUI_CHECK(packet.clipIntervals[0].clip.width == 60);
	FLOWUI_CHECK(packet.clipIntervals[0].clip.height == 60);
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(packet.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(packet, validationIndices));
}

void unsupportedTransformsFailBeforePublication() {
	renderer::CommonViewportCompiler compiler{8, 4};
	for (const ViewportTransform mapping : std::array<ViewportTransform, 3>{
			 ViewportTransform{.xx = 0, .xy = -1, .yx = 1, .yy = 0}, ViewportTransform{.xy = 0.5f},
			 ViewportTransform{.xx = -1}}) {
		auto callback = renderer::OwnedCommonViewportCallback::create(
			[mapping](CommonViewportContext& context) noexcept -> Status {
				const std::array<ViewportCommand, 3> commands{
					ViewportPushTransform{mapping}, ViewportRectangle{.bounds = {0, 0, 10, 10}},
					ViewportPopTransform{}};
				return context.draw(commands);
			});
		const auto result = prepare(compiler, callback);
		FLOWUI_CHECK(!result && result.error().code == ErrorCode::ViewportConfigurationInvalid);
		renderer::OwnedCommonViewportCallback empty{};
		const auto cameraResult = prepare(
			compiler, empty, {}, {.view = {.worldToLogical = mapping}, .pixelExtent = {200, 100}});
		FLOWUI_CHECK(!cameraResult &&
					 cameraResult.error().code == ErrorCode::ViewportConfigurationInvalid);
	}
	auto rounded = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const std::array<ViewportCommand, 3> commands{
				ViewportPushTransform{{.xx = 2, .yy = 3}},
				ViewportRectangle{.bounds = {0, 0, 10, 10}, .cornerRadii = {2, 2, 2, 2}},
				ViewportPopTransform{}};
			return context.draw(commands);
		});
	const auto result = prepare(compiler, rounded);
	FLOWUI_CHECK(!result && result.error().code == ErrorCode::ViewportConfigurationInvalid);
}

void malformedCommandsFailBeforePublication() {
	renderer::CommonViewportCompiler compiler{8, 4};
	for (const ViewportCommand command : std::array<ViewportCommand, 3>{
			 ViewportPopTransform{}, ViewportPushClip{{0, 0, 5, 5}},
			 ViewportRectangle{.bounds = {0, 0, std::numeric_limits<float>::quiet_NaN(), 1}}}) {
		auto callback = renderer::OwnedCommonViewportCallback::create(
			[command](CommonViewportContext& context) noexcept -> Status {
				return context.draw(std::span(&command, 1));
			});
		FLOWUI_CHECK(!prepare(compiler, callback));
	}
}

void inputMappingFitsCameraAndOutsideResults() {
	ViewportMetrics metrics{.view = {.worldToLogical = {.xx = 2, .yy = 2, .tx = 10, .ty = 20}},
							.logicalExtent = {100, 50},
							.pixelExtent = {200, 100}};
	const auto contained = FlowUi::test::requireValue(
		mapViewportInput(metrics, {50, 50}, {100, 100}, TextureFitMode::Contain));
	FLOWUI_CHECK(contained.inside);
	FLOWUI_CHECK(contained.logical == Point2D(50, 25));
	FLOWUI_CHECK(contained.world == Point2D(20, 2.5f));
	const auto letterbox = FlowUi::test::requireValue(
		mapViewportInput(metrics, {50, 10}, {100, 100}, TextureFitMode::Contain));
	FLOWUI_CHECK(!letterbox.inside);
	const auto covered = FlowUi::test::requireValue(
		mapViewportInput(metrics, {0, 50}, {100, 100}, TextureFitMode::Cover));
	FLOWUI_CHECK(covered.inside);
	FLOWUI_CHECK(covered.logical == Point2D(25, 25));
	const auto nativePixels = FlowUi::test::requireValue(
		mapViewportInput(metrics, {50, 50}, {100, 100}, TextureFitMode::None, {2, 2}));
	FLOWUI_CHECK(nativePixels.inside);
	FLOWUI_CHECK(nativePixels.pixels == Point2D(100, 50));
	metrics.view.worldToLogical.xx = 0;
	FLOWUI_CHECK(!mapViewportInput(metrics, {50, 50}, {100, 100}, TextureFitMode::Stretch));
	metrics.view.worldToLogical.xx = 2;
	FLOWUI_CHECK(!mapViewportInput(metrics, {}, {}, TextureFitMode::Stretch));
}

void explicitSamplingAndAuthoredColorPreservation() {
	renderer::CommonViewportCompiler compiler{8, 2};
	Resolver resolver{&compiler};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const auto image = context.resources().useTexture(TextureRef{.handle = {1, 1}});
			if (!image)
				return unexpectedError(image.error());
			const std::array<ViewportCommand, 2> commands{
				ViewportImage{.image = *image,
							  .bounds = {0, 0, 20, 20},
							  .sampling = ViewportSampling::NearestClamp},
				ViewportImage{.image = *image,
							  .bounds = {20, 0, 20, 20},
							  .sampling = ViewportSampling::LinearClamp}};
			return context.draw(commands);
		});
	const auto packet =
		FlowUi::test::requireValue(prepare(compiler, callback, resolver.bindings()));
	FLOWUI_CHECK(packet.primitives[0].samplingFilter == render::SamplingFilter::NearestClamp);
	FLOWUI_CHECK(packet.primitives[1].samplingFilter == render::SamplingFilter::LinearClamp);
	FLOWUI_CHECK(packet.resources.size() == 1 && compiler.resources().size() == 1);
	FLOWUI_CHECK(packet.primitives[0].resourceIndex == packet.primitives[1].resourceIndex);
	FLOWUI_CHECK(compiler.resourceStats().requests == 2);
	FLOWUI_CHECK(compiler.resourceStats().inserts == 1 && compiler.resourceStats().reuseHits == 1);
	auto authoredColors = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const std::array<ViewportCommand, 3> commands{
				ViewportRectangle{.bounds = {0, 0, 20, 20}, .colorRgba8 = 0x800000ffu},
				ViewportRectangle{.bounds = {20, 0, 20, 20}, .colorRgba8 = 0x01080808u},
				ViewportRectangle{.bounds = {40, 0, 20, 20}, .colorRgba8 = 0x00abcdefu}};
			return context.draw(commands);
		});
	const auto authored = FlowUi::test::requireValue(prepare(compiler, authoredColors));
	FLOWUI_CHECK(authored.primitives[0].colorRgba8 == 0x800000ffu);
	FLOWUI_CHECK(authored.primitives[1].colorRgba8 == 0x01080808u);
	FLOWUI_CHECK(authored.primitives[2].colorRgba8 == 0x00abcdefu);
}

void retainedPacketsPreserveColorsAndHoldExactAtlas() {
	renderer::CommonViewportCompiler compiler{16, 8};
	Resolver resolver{&compiler};
	std::array<render::RenderPrimitive, 2> source{{{.bounds = {5, 6, 7, 8},
													.colorRgba8 = 0x800000ffu,
													.resourceIndex = 0,
													.kind = render::PrimitiveKind::Image},
												   {.bounds = {15, 16, 7, 8},
													.colorRgba8 = 0x8000ff00u,
													.atlasLayer = 1,
													.distanceRange = 4,
													.kind = render::PrimitiveKind::Glyph}}};
	const std::array<render::ClipInterval, 2> ranges{{{
														  .clip = {0, 0, 200, 100},
														  .firstPrimitive = 0,
														  .primitiveCount = 1,
													  },
													  {
														  .clip = {0, 0, 200, 100},
														  .firstPrimitive = 1,
														  .primitiveCount = 1,
													  }}};
	const std::array<render::PacketResource, 2> resources{
		{{.texture = {7, 2}},
		 {.texture = {8, 3},
		  .logicalLayerCount = 2,
		  .role = render::PacketResourceRole::GlyphDistanceFieldAtlas}}};
	source[1].resourceIndex = 1;
	const render::RenderPacket frozen{.primitives = source,
									  .clipIntervals = ranges,
									  .resources = resources,
									  .domainIdentity = 1,
									  .window = MainWindowId,
									  .frameEpoch = 9,
									  .targetExtent = {200, 100}};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[&](CommonViewportContext& context) noexcept -> Status {
			const auto preexisting = context.resources().useTexture(TextureRef{.handle = {9, 1}});
			if (!preexisting)
				return unexpectedError(preexisting.error());
			const std::array<ViewportCommand, 1> first{
				ViewportImage{.image = *preexisting, .bounds = {0, 0, 1, 1}}};
			const auto appended = context.draw(first);
			if (!appended)
				return appended;
			return renderer::CommonViewportAccess::appendFrozenPacket(context, frozen);
		});
	const auto packet =
		FlowUi::test::requireValue(prepare(compiler, callback, resolver.bindings()));
	source[0].bounds.x = 999;
	FLOWUI_CHECK(packet.primitives.size() == 3 && packet.resources.size() == 3);
	FLOWUI_CHECK(packet.primitives[1].bounds.x == 5 && packet.primitives[1].resourceIndex == 1);
	FLOWUI_CHECK(packet.primitives[1].colorRgba8 == 0x800000ffu);
	FLOWUI_CHECK(packet.primitives[2].colorRgba8 == 0x8000ff00u);
	FLOWUI_CHECK(packet.primitives[2].resourceIndex == 2);
	FLOWUI_CHECK(packet.resources[2].texture == TextureHandle(8, 3));
	FLOWUI_CHECK(packet.resources[2].role == render::PacketResourceRole::GlyphDistanceFieldAtlas);
	FLOWUI_CHECK(resolver.retainedCount == 3 && resolver.retained[2] == TextureHandle(8, 3));
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(packet.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(packet, validationIndices));
}

void checkedConstructionCoalescesMixedFamiliesWithoutRescan() {
	renderer::CommonViewportCompiler compiler{8, 2};
	Resolver resolver{&compiler};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const auto image = context.resources().useTexture(TextureRef{.handle = {4, 1}});
			if (!image)
				return unexpectedError(image.error());
			const std::array<ViewportCommand, 3> commands{
				ViewportRectangle{.bounds = {0, 0, 8, 8}},
				ViewportImage{.image = *image, .bounds = {1, 1, 8, 8}},
				ViewportRectangle{.bounds = {2, 2, 8, 8}}};
			return context.draw(commands);
		});
#ifndef NDEBUG
	const auto before = render::renderPacketValidationScanCount();
#endif
	const auto finalized = FlowUi::test::requireValue(compiler.prepare(
		callback, {.pixelExtent = {200, 100}}, resolver.bindings(), 1, MainWindowId, 7, 9));
#ifndef NDEBUG
	FLOWUI_CHECK(render::renderPacketValidationScanCount() == before);
#endif
	const auto& packet = finalized.view();
	FLOWUI_CHECK(packet.clipIntervals.size() == 1);
	FLOWUI_CHECK(packet.clipIntervals[0].primitiveCount == 3);
	FLOWUI_CHECK(packet.primitives[0].kind == render::PrimitiveKind::Shape);
	FLOWUI_CHECK(packet.primitives[1].kind == render::PrimitiveKind::Image);
	FLOWUI_CHECK(packet.primitives[2].kind == render::PrimitiveKind::Shape);
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(packet.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(packet, validationIndices));
#ifndef NDEBUG
	FLOWUI_CHECK(render::renderPacketValidationScanCount() == before + 1);
#endif
}

void frozenAtlasesAppendIndependentlyAndRemapBothKinds() {
	renderer::CommonViewportCompiler compiler{8, 8};
	Resolver resolver{&compiler};
	const std::array<render::RenderPrimitive, 2> primitives{
		render::RenderPrimitive{.bounds = {0, 0, 5, 5},
								.resourceIndex = 0,
								.atlasLayer = 1,
								.distanceRange = 4,
								.kind = render::PrimitiveKind::Glyph},
		render::RenderPrimitive{
			.bounds = {5, 0, 5, 5}, .resourceIndex = 1, .kind = render::PrimitiveKind::Image}};
	const std::array<render::ClipInterval, 1> intervals{
		render::ClipInterval{.clip = {0, 0, 200, 100}, .primitiveCount = 2}};
	const std::array<render::PacketResource, 2> firstResources{
		render::PacketResource{.texture = {8, 1},
							   .logicalLayerCount = 2,
							   .role = render::PacketResourceRole::GlyphDistanceFieldAtlas},
		render::PacketResource{.texture = {9, 1}}};
	const std::array<render::PacketResource, 2> secondResources{
		render::PacketResource{.texture = {10, 1},
							   .logicalLayerCount = 3,
							   .role = render::PacketResourceRole::GlyphDistanceFieldAtlas},
		render::PacketResource{.texture = {9, 1}}};
	const render::RenderPacket first{.primitives = primitives,
									 .clipIntervals = intervals,
									 .resources = firstResources,
									 .domainIdentity = 1,
									 .window = MainWindowId,
									 .frameEpoch = 5,
									 .targetExtent = {200, 100}};
	auto second = first;
	second.resources = secondResources;
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[&](CommonViewportContext& context) noexcept -> Status {
			const auto appended =
				renderer::CommonViewportAccess::appendFrozenPacket(context, first);
			if (!appended)
				return appended;
			return renderer::CommonViewportAccess::appendFrozenPacket(context, second);
		});
	const auto packet =
		FlowUi::test::requireValue(prepare(compiler, callback, resolver.bindings()));
	FLOWUI_CHECK(packet.resources.size() == 3 && packet.primitives.size() == 4);
	FLOWUI_CHECK(packet.resources[0].texture == TextureHandle(8, 1));
	FLOWUI_CHECK(packet.resources[2].texture == TextureHandle(10, 1));
	FLOWUI_CHECK(packet.resources[1].texture == TextureHandle(9, 1));
	const std::array<uint32_t, 4> expectedIndices{0, 1, 2, 1};
	for (size_t primitiveIndex = 0; primitiveIndex < packet.primitives.size(); ++primitiveIndex)
		FLOWUI_CHECK(packet.primitives[primitiveIndex].resourceIndex ==
					 expectedIndices[primitiveIndex]);
	FLOWUI_CHECK(packet.clipIntervals.size() == 1);
	FLOWUI_CHECK(packet.clipIntervals[0].primitiveCount == 4);
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(packet.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(packet, validationIndices));
}

void frozenImportsCanonicalizeEverySourceIndex() {
	renderer::CommonViewportCompiler compiler{8, 3};
	Resolver resolver{&compiler};
	const std::array<render::PacketResource, 3> resources{
		render::PacketResource{.texture = {7, 1}}, render::PacketResource{.texture = {8, 1}},
		render::PacketResource{.texture = {7, 1}}};
	const std::array<render::RenderPrimitive, 3> primitives{
		render::RenderPrimitive{
			.bounds = {1, 0, 5, 5}, .resourceIndex = 2, .kind = render::PrimitiveKind::Image},
		render::RenderPrimitive{
			.bounds = {2, 0, 5, 5}, .resourceIndex = 1, .kind = render::PrimitiveKind::Image},
		render::RenderPrimitive{
			.bounds = {3, 0, 5, 5}, .resourceIndex = 0, .kind = render::PrimitiveKind::Image}};
	const std::array<render::ClipInterval, 1> intervals{
		render::ClipInterval{.clip = {0, 0, 200, 100}, .primitiveCount = 3}};
	const render::RenderPacket frozen{.primitives = primitives,
									  .clipIntervals = intervals,
									  .resources = resources,
									  .domainIdentity = 1,
									  .window = 17,
									  .frameEpoch = 99,
									  .publicationRevision = 42,
									  .targetExtent = {200, 100}};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[&](CommonViewportContext& context) noexcept -> Status {
			const auto image = context.resources().useTexture(TextureRef{.handle = {7, 1}});
			if (!image)
				return unexpectedError(image.error());
			const std::array<ViewportCommand, 1> first{
				ViewportImage{.image = *image, .bounds = {0, 0, 1, 1}}};
			if (const auto drawn = context.draw(first); !drawn)
				return drawn;
			return renderer::CommonViewportAccess::appendFrozenPacket(context, frozen);
		});
	const auto packet =
		FlowUi::test::requireValue(prepare(compiler, callback, resolver.bindings()));
	FLOWUI_CHECK(packet.resources.size() == 2 && packet.primitives.size() == 4);
	FLOWUI_CHECK(packet.window == MainWindowId && packet.frameEpoch == 1 &&
				 packet.publicationRevision == 1);
	const std::array<uint32_t, 4> expected{0, 0, 1, 0};
	for (size_t primitiveIndex = 0; primitiveIndex < expected.size(); ++primitiveIndex) {
		FLOWUI_CHECK(packet.primitives[primitiveIndex].resourceIndex == expected[primitiveIndex]);
		FLOWUI_CHECK(packet.primitives[primitiveIndex].bounds.x ==
					 static_cast<float>(primitiveIndex));
	}
	FLOWUI_CHECK(compiler.resourceStats().requests == 4 && compiler.resourceStats().reuseHits == 2);
	FLOWUI_CHECK(compiler.liveBytes() <= compiler.capacityBytes());
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(packet.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(packet, validationIndices));

	renderer::CommonViewportCompiler bounded{8, 2};
	Resolver boundedResolver{&bounded};
	FLOWUI_CHECK(!prepare(bounded, callback, boundedResolver.bindings()));
	FLOWUI_CHECK(bounded.resources().empty());
}

void fullFrozenDestinationAllowsExistingHandles() {
	renderer::CommonViewportCompiler compiler{8, 1};
	Resolver resolver{&compiler};
	const std::array<render::PacketResource, 1> resources{
		render::PacketResource{.texture = {7, 1}}};
	const std::array<render::RenderPrimitive, 1> primitives{render::RenderPrimitive{
		.bounds = {0, 0, 5, 5}, .resourceIndex = 0, .kind = render::PrimitiveKind::Image}};
	const std::array<render::ClipInterval, 1> intervals{
		render::ClipInterval{.clip = {0, 0, 200, 100}, .primitiveCount = 1}};
	const render::RenderPacket frozen{.primitives = primitives,
									  .clipIntervals = intervals,
									  .resources = resources,
									  .domainIdentity = 1,
									  .window = MainWindowId,
									  .frameEpoch = 99,
									  .targetExtent = {200, 100}};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[&](CommonViewportContext& context) noexcept -> Status {
			if (const auto first =
					renderer::CommonViewportAccess::appendFrozenPacket(context, frozen);
				!first)
				return first;
			return renderer::CommonViewportAccess::appendFrozenPacket(context, frozen);
		});
	const auto packet =
		FlowUi::test::requireValue(prepare(compiler, callback, resolver.bindings()));
	FLOWUI_CHECK(packet.resources.size() == 1 && packet.primitives.size() == 2);
	FLOWUI_CHECK(packet.primitives[0].resourceIndex == 0 &&
				 packet.primitives[1].resourceIndex == 0);
	FLOWUI_CHECK(compiler.resourceStats().reuseHits == 1);
}

void frozenValidationPreservesDestinationConsistencyAndBounds() {
	renderer::CommonViewportCompiler compiler{8, 2};
	Resolver resolver{&compiler};
	std::array<render::PacketResource, 1> resources{
		render::PacketResource{.texture = {7, 1},
							   .logicalLayerCount = 2,
							   .role = render::PacketResourceRole::GlyphDistanceFieldAtlas}};
	std::array<render::RenderPrimitive, 1> primitives{
		render::RenderPrimitive{.bounds = {0, 0, 5, 5},
								.resourceIndex = 0,
								.atlasLayer = 1,
								.distanceRange = 4,
								.kind = render::PrimitiveKind::Glyph}};
	const std::array<render::ClipInterval, 1> intervals{
		render::ClipInterval{.clip = {0, 0, 200, 100}, .primitiveCount = 1}};
	const render::RenderPacket frozen{.primitives = primitives,
									  .clipIntervals = intervals,
									  .resources = resources,
									  .domainIdentity = 1,
									  .window = MainWindowId,
									  .frameEpoch = 99,
									  .targetExtent = {200, 100}};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[&](CommonViewportContext& context) noexcept -> Status {
			if (const auto first =
					renderer::CommonViewportAccess::appendFrozenPacket(context, frozen);
				!first)
				return first;
			resources[0].logicalLayerCount = 3;
			return renderer::CommonViewportAccess::appendFrozenPacket(context, frozen);
		});
	FLOWUI_CHECK(!prepare(compiler, callback, resolver.bindings()));
	FLOWUI_CHECK(compiler.resources().empty());
	primitives[0].resourceIndex = 1;
	auto malformed = renderer::OwnedCommonViewportCallback::create(
		[&](CommonViewportContext& context) noexcept -> Status {
			return renderer::CommonViewportAccess::appendFrozenPacket(context, frozen);
		});
	FLOWUI_CHECK(!prepare(compiler, malformed, resolver.bindings()));
	primitives[0].resourceIndex = 0;
	const auto recovered =
		FlowUi::test::requireValue(prepare(compiler, malformed, resolver.bindings()));
	FLOWUI_CHECK(recovered.resources.size() == 1 && recovered.resources[0].logicalLayerCount == 3);
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(recovered.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(recovered, validationIndices));
}

void unusedFrozenDeclarationsRemainCanonical() {
	renderer::CommonViewportCompiler compiler{1, 3};
	Resolver resolver{&compiler};
	const std::array<render::PacketResource, 3> resources{
		render::PacketResource{.texture = {7, 1}}, render::PacketResource{.texture = {7, 1}},
		render::PacketResource{.texture = {8, 1}}};
	const render::RenderPacket frozen{.resources = resources,
									  .domainIdentity = 1,
									  .window = MainWindowId,
									  .frameEpoch = 1,
									  .targetExtent = {200, 100}};
	auto callback = renderer::OwnedCommonViewportCallback::create(
		[&](CommonViewportContext& context) noexcept -> Status {
			return renderer::CommonViewportAccess::appendFrozenPacket(context, frozen);
		});
	const auto packet =
		FlowUi::test::requireValue(prepare(compiler, callback, resolver.bindings()));
	FLOWUI_CHECK(packet.primitives.empty() && packet.resources.size() == 2);
	FLOWUI_CHECK(packet.resources[0].texture == TextureHandle(7, 1));
	FLOWUI_CHECK(packet.resources[1].texture == TextureHandle(8, 1));
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(packet.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(packet, validationIndices));
}

void computedOverflowAndResourceExhaustionRemainReusable() {
	renderer::CommonViewportCompiler compiler{8, 1};
	Resolver resolver{&compiler};
	auto overflow = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const std::array<ViewportCommand, 3> commands{
				ViewportPushTransform{{.xx = 2, .yy = 2}},
				ViewportRectangle{.bounds = {std::numeric_limits<float>::max(), 0, 1, 1}},
				ViewportPopTransform{}};
			return context.draw(commands);
		});
	FLOWUI_CHECK(!prepare(compiler, overflow));
	auto exhausted = renderer::OwnedCommonViewportCallback::create(
		[](CommonViewportContext& context) noexcept -> Status {
			const auto first = context.resources().useTexture(TextureRef{.handle = {1, 1}});
			const auto second = context.resources().useTexture(TextureRef{.handle = {2, 1}});
			if (!first || !second)
				return unexpectedError(
					makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			const std::array<ViewportCommand, 2> commands{
				ViewportImage{.image = *first, .bounds = {0, 0, 1, 1}},
				ViewportImage{.image = *second, .bounds = {1, 0, 1, 1}}};
			return context.draw(commands);
		});
	FLOWUI_CHECK(!prepare(compiler, exhausted, resolver.bindings()));
	renderer::OwnedCommonViewportCallback empty{};
	const auto packet = FlowUi::test::requireValue(prepare(compiler, empty));
	FLOWUI_CHECK(packet.primitives.empty() && packet.resources.empty() &&
				 packet.clipIntervals.empty());
}

#if FLOW_UI_DEV_MODE
void overlayFinalizationOrdersFamiliesAndInvalidatesFailures() {
	namespace tooling = FlowUi::devSystems::tooling;
	tooling::DevOverlayService service;
	tooling::DevOverlayCommandBuffer commands;
	std::deque<Font::FontFaceData> faces;
	Font::FontVariantData variant{};
	variant.fontSizePx = 10;
	variant.distanceRange = 4;
	variant.emSize = 10;
	variant.ascender = 8;
	variant.descender = -2;
	variant.lineHeight = 12;
	variant.glyphs.emplace_back(Font::GlyphData{.codepoint = 'A',
												.planeRight = 5,
												.planeTop = 8,
												.imageRight = 5,
												.imageTop = 8,
												.advanceX = 6});
	variant.unicodeToGlyphIndex.emplace('A', 0);
	Font::FontFaceData face{};
	face.atlasLayer = 1;
	face.atlasWidth = face.atlasHeight = face.sourceAtlasWidth = face.sourceAtlasHeight = 16;
	face.variants.emplace_back(std::move(variant));
	faces.emplace_back(std::move(face));
	FlowUi::detail::manager_storage::FontFrameView fonts{};
	fonts.fonts = &faces;
	fonts.fontCount = 1;
	fonts.atlasTexture = {3, 2};
	fonts.atlas.layersUsed = 2;
	fonts.publicationRevision = 8;
	const render::PacketTarget target{.domainIdentity = 1,
									  .window = MainWindowId,
									  .frameEpoch = 5,
									  .publicationRevision = 8,
									  .extent = {200, 100}};
	tooling::DevOverlayPrimitive image{};
	image.kind = tooling::DevOverlayPrimitiveKind::TextureQuad;
	image.bounds = {0, 0, 10, 10};
	image.texture = {.handle = {4, 1}, .storageDomainIdentity = 1};
	commands.primitives.emplace_back(image);
	tooling::DevOverlayPrimitive text{};
	text.kind = tooling::DevOverlayPrimitiveKind::TextLabel;
	text.bounds = {0, 0, 10, 10};
	text.textLabel = "A";
	text.textSizePoints = 10;
	commands.primitives.emplace_back(text);
	tooling::DevOverlayPrimitive shape{};
	shape.bounds = {0, 0, 10, 10};
	commands.primitives.emplace_back(shape);
#ifndef NDEBUG
	const auto before = render::renderPacketValidationScanCount();
#endif
	FLOWUI_CHECK(service.compilePacket(commands, fonts, 1, 1, 1, target));
	FLOWUI_CHECK(commands.packet.has_value());
#ifndef NDEBUG
	FLOWUI_CHECK(render::renderPacketValidationScanCount() == before);
#endif
	const auto& packet = commands.packet->view();
	FLOWUI_CHECK(packet.primitives.size() == 3 && packet.clipIntervals.size() == 1);
	FLOWUI_CHECK(packet.primitives[0].kind == render::PrimitiveKind::Shape);
	FLOWUI_CHECK(packet.primitives[1].kind == render::PrimitiveKind::Glyph);
	FLOWUI_CHECK(packet.primitives[2].kind == render::PrimitiveKind::Image);
	FLOWUI_CHECK(packet.resources[packet.primitives[1].resourceIndex].texture ==
				 fonts.atlasTexture);
	FLOWUI_CHECK(packet.primitives[1].atlasLayer == 1);
	std::vector<uint32_t> validationIndices(FlowUi::test::requireValue(
		render::packetResourceBucketCount(packet.resources.size())));
	FLOWUI_CHECK(render::validateRenderPacket(packet, validationIndices));
	{
		// Ordinary UI and the sidecar emit separately into one full resource table.
		commands.primitives.emplace_back(image);
		const auto capacity = service.preparePacketBacking(commands);
		FLOWUI_CHECK(capacity && commands.resources.empty() && !commands.packet);
		std::array<render::PacketResource, 3> resources{};
		std::array<uint32_t, 6> buckets{};
		render::CheckedPacketResources shared(target, resources, buckets);
		const auto imageIndex =
			FlowUi::test::requireValue(shared.internResource({.texture = {6, 1}}));
		const auto atlasIndex = FlowUi::test::requireValue(
			shared.internResource({.texture = fonts.atlasTexture,
								   .logicalLayerCount = fonts.atlas.layersUsed,
								   .role = render::PacketResourceRole::GlyphDistanceFieldAtlas}));
		FLOWUI_CHECK(imageIndex == 0 && atlasIndex == 1);
		std::array<render::RenderPrimitive, 1> ordinaryPrimitives{};
		std::array<render::ClipInterval, 1> ordinaryClips{};
		render::CheckedPacketBuilder ordinary(shared, ordinaryPrimitives, ordinaryClips);
		FLOWUI_CHECK(ordinary.append({.bounds = {0, 0, 5, 8},
									  .resourceIndex = atlasIndex,
									  .atlasLayer = 1,
									  .distanceRange = 4,
									  .kind = render::PrimitiveKind::Glyph},
									 {0, 0, 200, 100}));
		render::CheckedPacketBuilder sidecar(shared, commands.compiledPrimitives,
											 commands.clipIntervals);
		FLOWUI_CHECK(service.emitPacket(commands, fonts, 1, 1, 1, sidecar));
		FLOWUI_CHECK(shared.resourceCount() == 3 && shared.stats().inserts == 3 &&
					 shared.stats().reuseHits == 2);
		FLOWUI_CHECK(shared.seal());
		const auto uiPacket = FlowUi::test::requireValue(ordinary.finish());
		const auto overlayPacket = FlowUi::test::requireValue(sidecar.finish());
		FLOWUI_CHECK(uiPacket.view().resources.data() == overlayPacket.view().resources.data());
		FLOWUI_CHECK(uiPacket.view().resources.size() == overlayPacket.view().resources.size());
		FLOWUI_CHECK(uiPacket.view().primitives[0].resourceIndex ==
					 overlayPacket.view().primitives[1].resourceIndex);
		FLOWUI_CHECK(overlayPacket.view().primitives[2].resourceIndex == 2);
		FLOWUI_CHECK(overlayPacket.view().primitives[3].resourceIndex == 2);
		FLOWUI_CHECK(uiPacket.view().resources[2].texture == image.texture.handle);
		FLOWUI_CHECK(render::validateRenderPacket(uiPacket.view(), buckets));
		FLOWUI_CHECK(render::validateRenderPacket(overlayPacket.view(), buckets));
		FLOWUI_CHECK(!commands.packet); // Only the frame owner publishes the combined candidate.
		commands.primitives.pop_back();
	}
	{
		// Empty ordinary UI still shares the sidecar's first atlas declaration safely.
		tooling::DevOverlayCommandBuffer sidecarOnly;
		sidecarOnly.primitives.emplace_back(text);
		FLOWUI_CHECK(service.preparePacketBacking(sidecarOnly));
		std::array<render::PacketResource, 1> resources{};
		std::array<uint32_t, 2> buckets{};
		render::CheckedPacketResources shared(target, resources, buckets);
		render::CheckedPacketBuilder ordinary(shared, {}, {});
		render::CheckedPacketBuilder sidecar(shared, sidecarOnly.compiledPrimitives,
											 sidecarOnly.clipIntervals);
		FLOWUI_CHECK(service.emitPacket(sidecarOnly, fonts, 1, 1, 1, sidecar));
		FLOWUI_CHECK(shared.seal());
		const auto uiPacket = FlowUi::test::requireValue(ordinary.finish());
		const auto overlayPacket = FlowUi::test::requireValue(sidecar.finish());
		FLOWUI_CHECK(uiPacket.view().primitives.empty() && uiPacket.view().resources.size() == 1);
		FLOWUI_CHECK(overlayPacket.view().primitives.size() == 1);
		FLOWUI_CHECK(uiPacket.view().resources.data() == overlayPacket.view().resources.data());
		FLOWUI_CHECK(overlayPacket.view().primitives[0].resourceIndex == 0);
		FLOWUI_CHECK(uiPacket.view().resources[0].texture == fonts.atlasTexture);
		FLOWUI_CHECK(render::validateRenderPacket(uiPacket.view(), buckets));
		FLOWUI_CHECK(render::validateRenderPacket(overlayPacket.view(), buckets));
	}
	{
		// A failed sidecar emission does not publish an already emitted ordinary layer.
		FLOWUI_CHECK(service.preparePacketBacking(commands));
		std::array<render::PacketResource, 3> resources{};
		std::array<uint32_t, 6> buckets{};
		render::CheckedPacketResources shared(target, resources, buckets);
		std::array<render::RenderPrimitive, 1> ordinaryPrimitives{};
		std::array<render::ClipInterval, 1> ordinaryClips{};
		render::CheckedPacketBuilder ordinary(shared, ordinaryPrimitives, ordinaryClips);
		FLOWUI_CHECK(ordinary.append({.bounds = {0, 0, 1, 1}}, {0, 0, 200, 100}));
		render::CheckedPacketBuilder sidecar(shared, commands.compiledPrimitives,
											 commands.clipIntervals);
		const auto savedDomain = commands.primitives[0].texture.storageDomainIdentity;
		commands.primitives[0].texture.storageDomainIdentity = 99;
		FLOWUI_CHECK(!service.emitPacket(commands, fonts, 1, 1, 1, sidecar));
		FLOWUI_CHECK(!commands.packet);
		commands.primitives[0].texture.storageDomainIdentity = savedDomain;
		// The frame discards these builders; standalone compilation below starts fresh.
	}
	auto wrongPublication = target;
	++wrongPublication.publicationRevision;
	const auto mismatched = service.compilePacket(commands, fonts, 1, 1, 1, wrongPublication);
	FLOWUI_CHECK(!mismatched && mismatched.error().code == ErrorCode::RendererGenerationStale);
	FLOWUI_CHECK(!commands.packet);
	FLOWUI_CHECK(service.compilePacket(commands, fonts, 1, 1, 1, target));
	commands.primitives.back().bounds.width = -1;
	FLOWUI_CHECK(!service.compilePacket(commands, fonts, 1, 1, 1, target));
	FLOWUI_CHECK(!commands.packet && commands.compiledPrimitives.empty() &&
				 commands.resources.empty());
	commands.clear();
	FLOWUI_CHECK(service.compilePacket(commands, fonts, 1, 1, 1, target));
	FLOWUI_CHECK(commands.packet && commands.packet->view().primitives.empty());
	commands.clear();
	FLOWUI_CHECK(!commands.packet);
}
#endif

void boundedWorkReportsRetainRejectedSinkAndReservedCompletion() {
	renderer::WorkReportQueue queue{};
	auto reporting = FlowUi::test::requireValue(queue.reserve());
	const auto attempt = reporting.attemptIdentity();
	renderer::WorkReport work{
		.receipt = {.window = MainWindowId,
					.serial = 77,
					.domainIdentity = 9,
					.domainEpoch = 2,
					.scope = FlowUi::detail::storage::FrameScope::OffscreenJob},
		.graphicsDomainIdentity = 4,
		.deviceEpoch = 2,
		.attemptIdentity = attempt,
		.frameEpoch = 13,
		.targetGeneration = 8,
		.window = MainWindowId,
		.scope = FlowUi::detail::storage::FrameScope::OffscreenJob,
		.operation = renderer::WorkOperation::ViewportJob};
	reporting.publish(work);
	struct SinkState {
		uint64_t last = 0, blockedSequence = 0;
		uint32_t accepted = 0;
		bool block = true;
	} state;
	renderer::RuntimeEventSink sink{
		&state, +[](void* context, const renderer::RuntimeEvent& event) noexcept {
			auto& observed = *static_cast<SinkState*>(context);
			if (observed.block) {
				observed.blockedSequence = event.sequence;
				return false;
			}
			if (event.sequence <= observed.last)
				return false;
			observed.last = event.sequence;
			++observed.accepted;
			return true;
		}};
	const auto blocked = queue.collect({.maximumCompletions = 8}, sink);
	FLOWUI_CHECK(blocked.remaining && blocked.deliveredReports == 0 &&
				 queue.pendingReports() == 1 && queue.reservedReports() == 1);
	for (uint32_t filled = 0; filled < renderer::WorkReportQueue::capacity - 2; ++filled) {
		auto slot = FlowUi::test::requireValue(queue.reserve(1));
		slot.publish(renderer::WorkReport{.outcome = renderer::WorkReportOutcome::Cancelled});
	}
	FLOWUI_CHECK(!queue.reserve(1));
	work.outcome = renderer::WorkReportOutcome::Completed;
	work.stage = renderer::WorkReportStage::Completion;
	reporting.publish(work);
	FLOWUI_CHECK(queue.pendingReports() == renderer::WorkReportQueue::capacity &&
				 queue.reservedReports() == 0);
	FLOWUI_CHECK(queue.collect({.maximumCompletions = 1}, sink).deliveredReports == 0);
	FLOWUI_CHECK(state.blockedSequence == 1);
	state.block = false;
	const auto first = queue.collect({.maximumCompletions = 1}, sink);
	FLOWUI_CHECK(first.deliveredReports == 1 && state.last == state.blockedSequence);
	const auto rest =
		queue.collect({.maximumCompletions = renderer::WorkReportQueue::capacity}, sink);
	FLOWUI_CHECK(!rest.remaining && state.accepted == renderer::WorkReportQueue::capacity);
	FLOWUI_CHECK(queue.pendingReports() == 0 && queue.reservedReports() == 0);
	auto reusable = FlowUi::test::requireValue(queue.reserve());
	auto moved = std::move(reusable);
	FLOWUI_CHECK(!reusable && moved);
	moved.reset();
	FLOWUI_CHECK(queue.reservedReports() == 0);
}
} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("geometry snapshot and logical units", geometryOwnershipAndUnits);
	runner.run("painter order and frozen clips", painterOrderAndFrozenClips);
	runner.run("latched failures discard partial candidates",
			   latchedFailuresAndNoPartialPublication);
	runner.run("resource tokens remain attempt scoped", attemptScopedResources);
	runner.run("axis-aligned border geometry and clips", axisAlignedBordersAndClips);
	runner.run("unsupported transforms reject before publication",
			   unsupportedTransformsFailBeforePublication);
	runner.run("malformed commands reject before publication",
			   malformedCommandsFailBeforePublication);
	runner.run("fit/crop camera inverse and outside input mapping",
			   inputMappingFitsCameraAndOutsideResults);
	runner.run("explicit clamp reconstruction and authored color preservation",
			   explicitSamplingAndAuthoredColorPreservation);
	runner.run("retained packet colors, resource remapping and exact glyph atlas",
			   retainedPacketsPreserveColorsAndHoldExactAtlas);
	runner.run("checked mixed-family construction avoids rescanning",
			   checkedConstructionCoalescesMixedFamiliesWithoutRescan);
	runner.run("multiple frozen atlases remap glyph and image declarations",
			   frozenAtlasesAppendIndependentlyAndRemapBothKinds);
	runner.run("frozen duplicate declarations remap every source index",
			   frozenImportsCanonicalizeEverySourceIndex);
	runner.run("full frozen destination reuses existing handles",
			   fullFrozenDestinationAllowsExistingHandles);
	runner.run("frozen validation preserves destination consistency and index safety",
			   frozenValidationPreservesDestinationConsistencyAndBounds);
	runner.run("unused frozen declarations remain checked and canonical",
			   unusedFrozenDeclarationsRemainCanonical);
	runner.run("computed overflow and resource exhaustion preserve reuse",
			   computedOverflowAndResourceExhaustionRemainReusable);
#if FLOW_UI_DEV_MODE
	runner.run("overlay finalization preserves composition and rejects stale candidates",
			   overlayFinalizationOrdersFamiliesAndInvalidatesFailures);
#endif
	runner.run("bounded report backpressure retains events and future completion capacity",
			   boundedWorkReportsRetainRejectedSinkAndReservedCompletion);
	return runner.finish();
}
