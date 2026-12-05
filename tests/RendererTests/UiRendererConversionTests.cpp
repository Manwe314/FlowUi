#include "FlowUi/Public/Core/graphics/TextureRef.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>

#include "FlowUi/Private/Core/managers/inputFields/InputFieldRenderOverrides.hpp"
#include "FlowUi/Private/Core/input/InputQueue.hpp"
#include "FlowUi/Private/Core/renderPreparation/UiRenderCompiler.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/Core/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/text/TextLayoutService.hpp"
#include "FlowUi/Public/Core/errorManagement/Exception.hpp"
#include <vector>

namespace {

using FlowUi::detail::growUiInstanceCapacity;
using FlowUi::detail::InputFieldFrameOverrides;

namespace render = FlowUi::detail::render;

Clay_RenderCommandArray commandArray(std::span<Clay_RenderCommand> commands) {
	return Clay_RenderCommandArray{
		.capacity = static_cast<int32_t>(commands.size()),
		.length = static_cast<int32_t>(commands.size()),
		.internalArray = commands.data(),
	};
}

void testInstanceCapacityGrowth() {
	constexpr uint64_t oneMiB = 1024ull * 1024ull;
	FLOWUI_CHECK(growUiInstanceCapacity(0, 1, oneMiB) == oneMiB);
	FLOWUI_CHECK(growUiInstanceCapacity(oneMiB, oneMiB, oneMiB) == oneMiB);
	FLOWUI_CHECK(growUiInstanceCapacity(oneMiB, oneMiB + 1, oneMiB) == oneMiB + oneMiB / 2);
	FLOWUI_CHECK(growUiInstanceCapacity(37, 0, oneMiB) == 37);
	FLOWUI_CHECK_THROWS(growUiInstanceCapacity(
		std::numeric_limits<uint64_t>::max() - 1u,
		std::numeric_limits<uint64_t>::max(),
		oneMiB));
}

void testBoundedTextInputPolicies() {
	FlowUi::detail::InputQueue dropNewest(2u, FlowUi::InputQueueOverflowPolicy::DropNewest);
	dropNewest.pushChar(U'a');
	dropNewest.pushChar(U'b');
	dropNewest.pushChar(U'c');
	const FlowUi::FrameInput newestFrame = dropNewest.drain(0.01);
	FLOWUI_CHECK(newestFrame.text == std::vector<char32_t>({U'a', U'b'}));
	FLOWUI_CHECK(newestFrame.droppedTextInputCount == 1u);

	FlowUi::detail::InputQueue dropOldest(2u, FlowUi::InputQueueOverflowPolicy::DropOldest);
	dropOldest.pushChar(U'a');
	dropOldest.pushChar(U'b');
	dropOldest.pushChar(U'c');
	const FlowUi::FrameInput oldestFrame = dropOldest.drain(0.01);
	FLOWUI_CHECK(oldestFrame.text == std::vector<char32_t>({U'b', U'c'}));
	FLOWUI_CHECK(oldestFrame.droppedTextInputCount == 1u);

	dropOldest.pushChar(U'd');
	const FlowUi::FrameInput reusedFrame = dropOldest.drain(0.01);
	FLOWUI_CHECK(reusedFrame.text == std::vector<char32_t>({U'd'}));
	FLOWUI_CHECK(reusedFrame.droppedTextInputCount == 0u);
}

struct PacketFixture {
	std::array<render::RenderPrimitive, 64> primitives{};
	std::array<render::ClipInterval, 32> ranges{};
	std::array<render::PacketResource, 32> resources{};
	std::array<render::RenderRect, 32> clips{};
	std::array<uint32_t, 64> canonicalIndices{};
	FlowUi::detail::text::TextLayoutService textService;

	FlowUi::Result<render::CompiledUiPacket> compile(std::span<Clay_RenderCommand> commands,
													 const InputFieldFrameOverrides& overrides = {},
													 float scaleX = 1.0f, float scaleY = 1.0f) {
		FlowUi::detail::manager_storage::FontFrameView fontView{};
		fontView.atlasTexture = {1u, 1u};
		fontView.publicationRevision = 31u;
		return render::compileUiPacket(commandArray(commands), overrides, &fontView, textService,
									   {320u, 240u}, 1.0f, scaleX, scaleY,
									   {primitives, ranges, resources, clips, canonicalIndices},
									   12u, 31u, 7u, FlowUi::MainWindowId);
	}
};

void testNeutralPacketPainterOrderAndLogicalResources() {
	PacketFixture fixture;
	FlowUi::TextureRef texture{.handle = {9u, 17u}};
	texture.sourceWidth = 80;
	texture.sourceHeight = 40;
	texture.fitMode = FlowUi::TextureFitMode::Contain;
	texture.tintEnabled = true;
	std::array<Clay_RenderCommand, 5> commands{};
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_RECTANGLE;
	commands[0].boundingBox = {1.5f, 2.5f, 30.0f, 40.0f};
	commands[0].renderData.rectangle.backgroundColor = {255.0f, 128.0f, 0.0f, 64.0f};
	commands[0].renderData.rectangle.cornerRadius = {1.0f, 2.0f, 3.0f, 4.0f};
	commands[1].commandType = CLAY_RENDER_COMMAND_TYPE_SCISSOR_START;
	commands[1].boundingBox = {5.0f, 6.0f, 20.0f, 30.0f};
	commands[2].commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
	commands[2].boundingBox = {10.0f, 20.0f, 40.0f, 40.0f};
	commands[2].renderData.image.imageData = &texture;
	commands[3].commandType = CLAY_RENDER_COMMAND_TYPE_SCISSOR_END;
	commands[4] = commands[0];
	const auto compiled = fixture.compile(commands);
	FLOWUI_CHECK(compiled.has_value());
	const auto& packet = compiled->packet.view();
	FLOWUI_CHECK(packet.frameEpoch == 12u);
	FLOWUI_CHECK(packet.publicationRevision == 31u);
	FLOWUI_CHECK(packet.primitives.size() == 3u);
	FLOWUI_CHECK(packet.clipIntervals.size() == 3u);
	FLOWUI_CHECK(packet.resources.size() == 1u);
	FLOWUI_CHECK(packet.resources[0].texture == texture.handle);
	FLOWUI_CHECK(packet.primitives[1].resourceIndex == 0u);
	FLOWUI_CHECK(packet.primitives[0].resourceIndex == render::noPacketResource);
	FLOWUI_CHECK(packet.primitives[0].colorRgba8 == 0x400080ffu);
	FLOWUI_CHECK(packet.primitives[0].cornerRadii[0] == 1.0f);
	FLOWUI_CHECK(packet.primitives[1].bounds.x == 10.0f);
	FLOWUI_CHECK(packet.primitives[1].bounds.y == 30.0f);
	FLOWUI_CHECK(packet.primitives[1].bounds.width == 40.0f);
	FLOWUI_CHECK(packet.primitives[1].bounds.height == 20.0f);
	FLOWUI_CHECK(packet.primitives[1].tintEnabled);
	FLOWUI_CHECK(packet.clipIntervals[1].clip.x == 5.0f);
	FLOWUI_CHECK(packet.clipIntervals[1].clip.height == 30.0f);
	FLOWUI_CHECK(packet.clipIntervals[2].clip.width == 320.0f);
	// Snapshot owns the resource identity/geometry and never retains TextureRef payload pointers.
	texture.handle = {99u, 99u};
	FLOWUI_CHECK(packet.resources[0].texture.index == 9u);
	FLOWUI_CHECK(packet.resources[0].texture.generation == 17u);
	FLOWUI_CHECK(render::validateRenderPacket(packet, fixture.canonicalIndices).has_value());
}

void testPacketTargetAndGlyphPublicationValidation() {
	PacketFixture fixture;
	std::array<Clay_RenderCommand, 1> commands{};
	constexpr char text[] = "x";
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_TEXT;
	commands[0].boundingBox = {0.0f, 0.0f, 20.0f, 20.0f};
	commands[0].renderData.text.stringContents = {1, text, nullptr};
	const auto compiled = fixture.compile(commands);
	FLOWUI_CHECK(compiled.has_value());
	const auto& packet = compiled->packet.view();
	const render::PacketTarget target{7u, FlowUi::MainWindowId, 12u, 31u, {320u, 240u}};
	FLOWUI_CHECK(render::validatePacketTarget(packet, target));
	auto foreign = target;
	foreign.domainIdentity += 1u;
	FLOWUI_CHECK(!render::validatePacketTarget(packet, foreign));
	foreign = target;
	foreign.window += 1u;
	FLOWUI_CHECK(!render::validatePacketTarget(packet, foreign));
	foreign = target;
	foreign.frameEpoch += 1u;
	FLOWUI_CHECK(!render::validatePacketTarget(packet, foreign));
	foreign = target;
	foreign.publicationRevision += 1u;
	FLOWUI_CHECK(!render::validatePacketTarget(packet, foreign));
	foreign = target;
	foreign.extent.width += 1u;
	FLOWUI_CHECK(!render::validatePacketTarget(packet, foreign));
	fixture.primitives[0].atlasLayer = std::numeric_limits<uint32_t>::max();
	FLOWUI_CHECK(!render::validateRenderPacket(packet, fixture.canonicalIndices));
	fixture.primitives[0].atlasLayer = 0u;
	FlowUi::detail::manager_storage::FontFrameView fontView{};
	fontView.publicationRevision = 77u;
	const auto mislabeled = render::compileUiPacket(
		commandArray(commands), {}, &fontView, fixture.textService, {320u, 240u}, 1.0f, 1.0f, 1.0f,
		{fixture.primitives, fixture.ranges, fixture.resources, fixture.clips,
		 fixture.canonicalIndices},
		12u, 31u, 7u, FlowUi::MainWindowId);
	FLOWUI_CHECK(!mislabeled);
	FLOWUI_CHECK(mislabeled.error().code == FlowUi::ErrorCode::RendererGenerationStale);
}

void testCompilerConstructsIndependentlyValidPackets() {
	PacketFixture fixture;
	FlowUi::TextureRef texture{.handle = {3u, 5u}};
	texture.sourceWidth = 80;
	texture.sourceHeight = 40;
	constexpr char text[] = "glyph";
	std::array<Clay_RenderCommand, 6> commands{};
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_SCISSOR_START;
	commands[0].boundingBox = {0.25f, 0.5f, 200.0f, 180.0f};
	commands[1].commandType = CLAY_RENDER_COMMAND_TYPE_RECTANGLE;
	commands[1].renderData.rectangle.backgroundColor = {10.0f, 20.0f, 30.0f, 40.0f};
	commands[2].commandType = CLAY_RENDER_COMMAND_TYPE_BORDER;
	commands[2].renderData.border.width.left = 2u;
	commands[2].renderData.border.width.bottom = 3u;
	commands[3].commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
	commands[3].renderData.image.imageData = &texture;
	commands[4].commandType = CLAY_RENDER_COMMAND_TYPE_TEXT;
	commands[4].renderData.text.stringContents = {5, text, nullptr};
	commands[5].commandType = CLAY_RENDER_COMMAND_TYPE_SCISSOR_END;
	for (uint32_t sample = 0u; sample < 32u; ++sample) {
		for (size_t commandIndex = 1u; commandIndex < 5u; ++commandIndex)
			commands[commandIndex].boundingBox = {static_cast<float>(sample) * 0.25f,
												  static_cast<float>(commandIndex) * 0.5f,
												  20.0f + sample, 30.0f};
		texture.fitMode = static_cast<FlowUi::TextureFitMode>(sample % 4u);
		const auto compiled = fixture.compile(commands, {}, 1.0f + sample * 0.125f, 1.5f);
		FLOWUI_CHECK(compiled.has_value());
		FLOWUI_CHECK(render::validateRenderPacket(compiled->packet.view(), fixture.canonicalIndices));
		FLOWUI_CHECK(compiled->packet.view().primitives.size() == 4u);
	}
	commands[1].renderData.rectangle.cornerRadius.topLeft = std::numeric_limits<float>::infinity();
	FLOWUI_CHECK(!fixture.compile(commands));
	commands[1].renderData.rectangle.cornerRadius.topLeft = 0.0f;
	texture.uv0x = std::numeric_limits<float>::quiet_NaN();
	FLOWUI_CHECK(!fixture.compile(commands));
	texture.uv0x = 0.0f;
	texture.handle = {3u, 0u};
	FLOWUI_CHECK(!fixture.compile(commands));
}

void testCompilerRejectsNonfiniteAndBoundedFailures() {
	PacketFixture fixture;
	std::array<Clay_RenderCommand, 1> commands{};
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_RECTANGLE;
	commands[0].boundingBox = {0.0f, 0.0f, 20.0f, 20.0f};
	commands[0].renderData.rectangle.backgroundColor = {255.0f, 0.0f, 0.0f, 255.0f};
	FLOWUI_CHECK(!fixture.compile(commands, {}, std::numeric_limits<float>::infinity()));
	FLOWUI_CHECK(!fixture.compile(commands, {}, 0.0f));
	commands[0].renderData.rectangle.backgroundColor.r = std::numeric_limits<float>::quiet_NaN();
	FLOWUI_CHECK(!fixture.compile(commands));
	commands[0].renderData.rectangle.backgroundColor.r = 255.0f;
	commands[0].boundingBox.x = std::numeric_limits<float>::infinity();
	FLOWUI_CHECK(!fixture.compile(commands));
	commands[0].boundingBox.x = 0.0f;
	commands[0].boundingBox.width = std::numeric_limits<float>::max();
	FLOWUI_CHECK(!fixture.compile(commands, {}, 2.0f));
	commands[0].boundingBox.width = 20.0f;
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_SCISSOR_START;
	commands[0].boundingBox.x = std::numeric_limits<float>::quiet_NaN();
	FLOWUI_CHECK(!fixture.compile(commands));
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_RECTANGLE;
	commands[0].boundingBox.x = 0.0f;
	auto result = render::compileUiPacket(
		commandArray(commands), {}, nullptr, fixture.textService, {320u, 240u}, 1.0f, 1.0f, 1.0f,
		{{}, fixture.ranges, fixture.resources, fixture.clips, fixture.canonicalIndices}, 1u, 0u,
		1u, FlowUi::MainWindowId);
	FLOWUI_CHECK(!result);
	FLOWUI_CHECK(result.error().code == FlowUi::ErrorCode::RendererCapacityExceeded);
}

void testExactResourceIndexAndCompatibility() {
	const render::PacketTarget target{7u, FlowUi::MainWindowId, 9u, 11u, {64u, 64u}};
	std::array<render::PacketResource, 128> records{};
	std::array<uint32_t, 256> buckets{};
	render::CheckedPacketResources indexed(target, records, buckets);
	for (uint32_t resourceIndex = 0u; resourceIndex < records.size(); ++resourceIndex) {
		const auto inserted = indexed.internResource({.texture = {resourceIndex + 1u, 3u}});
		FLOWUI_CHECK(inserted && *inserted == resourceIndex);
	}
	FLOWUI_CHECK(indexed.stats().inserts == 128u);
	FLOWUI_CHECK(indexed.stats().maxProbeLength > 1u);
	const render::RenderPacket distinctPacket{.resources = indexed.resources(),
											  .domainIdentity = target.domainIdentity,
											  .window = target.window,
											  .frameEpoch = target.frameEpoch,
											  .publicationRevision = target.publicationRevision,
											  .targetExtent = target.extent};
	std::array<uint32_t, 256> distinctValidationScratch{};
	FLOWUI_CHECK(render::admitRenderPacket(distinctPacket, distinctValidationScratch));
	const auto fullHit = indexed.internResource({.texture = {128u, 3u}});
	FLOWUI_CHECK(fullHit && *fullHit == 127u);
	FLOWUI_CHECK(indexed.resourceCount() == 128u);
	FLOWUI_CHECK(!indexed.internResource({.texture = {129u, 3u}}));
	FLOWUI_CHECK(!indexed.seal());
	render::CheckedPacketResources collisionConflict(target, records, buckets);
	FlowUi::TextureHandle collidedHandle{};
	for (uint32_t resourceIndex = 0u; resourceIndex < records.size(); ++resourceIndex) {
		const uint64_t beforeProbes = collisionConflict.stats().probes;
		const FlowUi::TextureHandle handle{resourceIndex + 1u, 3u};
		FLOWUI_CHECK(collisionConflict.internResource({.texture = handle}));
		if (collisionConflict.stats().probes - beforeProbes > 1u)
			collidedHandle = handle;
	}
	FLOWUI_CHECK(static_cast<bool>(collidedHandle));
	const auto conflictingAppend = collisionConflict.appendResource(
		{.texture = collidedHandle, .role = render::PacketResourceRole::GlyphDistanceFieldAtlas});
	FLOWUI_CHECK(!conflictingAppend);
	FLOWUI_CHECK(conflictingAppend.error().code == FlowUi::ErrorCode::RenderCommandInvalid);
	FLOWUI_CHECK(!collisionConflict.seal());

	render::CheckedPacketResources mixed(target, records, buckets);
	const auto first = mixed.appendResource({.texture = {2u, 3u}});
	const auto duplicate = mixed.appendResource({.texture = {2u, 3u}});
	const auto interned = mixed.internResource({.texture = {2u, 3u}});
	const auto generation = mixed.internResource({.texture = {2u, 4u}});
	const auto fallback = mixed.internResource({.texture = {}});
	const auto fallbackHit = mixed.internResource({.texture = {}});
	FLOWUI_CHECK(first && duplicate && interned && generation && fallback && fallbackHit);
	FLOWUI_CHECK(*first == 0u && *duplicate == 1u && *interned == 0u);
	FLOWUI_CHECK(*generation == 2u && *fallback == 3u && *fallbackHit == 3u);
	FLOWUI_CHECK(mixed.seal());
	render::RenderPacket packet{.resources = mixed.resources(),
								.domainIdentity = target.domainIdentity,
								.window = target.window,
								.frameEpoch = target.frameEpoch,
								.publicationRevision = target.publicationRevision,
								.targetExtent = target.extent};
	std::array<uint32_t, 256> validationScratch{};
	FLOWUI_CHECK(render::admitRenderPacket(packet, validationScratch));
	records[1].role = render::PacketResourceRole::GlyphDistanceFieldAtlas;
	FLOWUI_CHECK(!render::admitRenderPacket(packet, validationScratch));
	FLOWUI_CHECK(!mixed.internResource({.texture = {2u, 3u}}));

	render::CheckedPacketResources conflict(target, records, buckets);
	FLOWUI_CHECK(
		conflict.internResource({.texture = {4u, 2u},
								 .logicalLayerCount = 2u,
								 .role = render::PacketResourceRole::GlyphDistanceFieldAtlas}));
	FLOWUI_CHECK(
		!conflict.internResource({.texture = {4u, 2u},
								  .logicalLayerCount = 3u,
								  .role = render::PacketResourceRole::GlyphDistanceFieldAtlas}));
	FLOWUI_CHECK(!conflict.seal());
	render::CheckedPacketResources undersized(target, records, std::span(buckets).first(255u));
	FLOWUI_CHECK(!undersized.status());
	FLOWUI_CHECK(!render::packetResourceBucketCount(std::numeric_limits<size_t>::max()));
	FLOWUI_CHECK(!render::validateRenderPacket(packet, std::span(validationScratch).first(1u)));

	render::CheckedPacketResources malformed(target, records, buckets);
	FLOWUI_CHECK(!malformed.internResource({.texture = {0u, 1u}}));
	render::CheckedPacketResources empty(target, {}, {});
	FLOWUI_CHECK(empty.seal());
}

void testSharedResourceLayersAndSealing() {
	const render::PacketTarget target{7u, FlowUi::MainWindowId, 9u, 11u, {64u, 64u}};
	const render::RenderRect clip{0.0f, 0.0f, 64.0f, 64.0f};
	std::array<render::PacketResource, 3> records{};
	std::array<uint32_t, 6> buckets{};
	std::array<render::RenderPrimitive, 2> uiPrimitives{}, sidecarPrimitives{};
	std::array<render::ClipInterval, 1> uiIntervals{}, sidecarIntervals{};
	render::CheckedPacketResources resources(target, records, buckets);
	render::CheckedPacketBuilder ui(resources, uiPrimitives, uiIntervals);
	render::CheckedPacketBuilder sidecar(resources, sidecarPrimitives, sidecarIntervals);
	const auto image = ui.internResource({.texture = {2u, 3u}});
	const render::PacketResource atlas{.texture = {3u, 4u},
									   .logicalLayerCount = 2u,
									   .role = render::PacketResourceRole::GlyphDistanceFieldAtlas};
	const auto uiAtlas = ui.internResource(atlas);
	const auto sidecarAtlas = sidecar.internResource(atlas);
	FLOWUI_CHECK(image && uiAtlas && sidecarAtlas && *uiAtlas == *sidecarAtlas);
	render::RenderPrimitive primitive{.resourceIndex = *image,
									  .kind = render::PrimitiveKind::Image};
	FLOWUI_CHECK(ui.append(primitive, clip));
	primitive.resourceIndex = *uiAtlas;
	primitive.kind = render::PrimitiveKind::Glyph;
	primitive.distanceRange = 2.0f;
	primitive.atlasLayer = 1u;
	FLOWUI_CHECK(ui.append(primitive, clip));
	FLOWUI_CHECK(sidecar.append(primitive, clip));
	FLOWUI_CHECK(sidecar.internResource({.texture = {4u, 5u}}));
	FLOWUI_CHECK(resources.resourceCount() == 3u);
	FLOWUI_CHECK(resources.stats().reuseHits == 1u);
	FLOWUI_CHECK(resources.seal());
	const auto uiPacket = ui.finish();
	const auto sidecarPacket = sidecar.finish();
	FLOWUI_CHECK(uiPacket && sidecarPacket);
	FLOWUI_CHECK(uiPacket->view().resources.data() == sidecarPacket->view().resources.data());
	FLOWUI_CHECK(uiPacket->view().resources.size() == 3u);
	FLOWUI_CHECK(sidecarPacket->view().resources.size() == 3u);
	FLOWUI_CHECK(render::validateRenderPacket(uiPacket->view(), buckets));
	FLOWUI_CHECK(render::validateRenderPacket(sidecarPacket->view(), buckets));
	FLOWUI_CHECK(!ui.append(primitive, clip));

	render::CheckedPacketResources fresh(target, records, buckets);
	render::CheckedPacketBuilder premature(fresh, uiPrimitives, uiIntervals);
	FLOWUI_CHECK(!premature.finish());
	FLOWUI_CHECK(fresh.seal());
	FLOWUI_CHECK(!premature.finish());
	FLOWUI_CHECK(!fresh.internResource(atlas));
}

void testCompilerInternsRepeatedImagesAndEmptyText() {
	PacketFixture fixture;
	std::array<FlowUi::TextureRef, 5> textures{};
	std::array<Clay_RenderCommand, 5> commands{};
	for (size_t commandIndex = 0u; commandIndex < commands.size(); ++commandIndex) {
		textures[commandIndex].handle = {9u, 3u};
		textures[commandIndex].sourceWidth = 20u;
		textures[commandIndex].sourceHeight = 10u;
		textures[commandIndex].fitMode =
			commandIndex == 4u ? FlowUi::TextureFitMode::None : FlowUi::TextureFitMode::Stretch;
		textures[commandIndex].tintEnabled = commandIndex % 2u == 0u;
		commands[commandIndex].commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
		commands[commandIndex].boundingBox = {float(commandIndex * 10u), 0.0f, 100.0f, 50.0f};
		commands[commandIndex].renderData.image.imageData = &textures[commandIndex];
		commands[commandIndex].renderData.image.backgroundColor = {float(commandIndex * 20u), 50.0f,
																   100.0f, 255.0f};
	}
	const auto compiled = fixture.compile(commands);
	FLOWUI_CHECK(compiled);
	const auto& packet = compiled->packet.view();
	FLOWUI_CHECK(packet.resources.size() == 1u);
	FLOWUI_CHECK(packet.primitives.size() == 5u);
	for (size_t primitiveIndex = 0u; primitiveIndex < packet.primitives.size(); ++primitiveIndex) {
		FLOWUI_CHECK(packet.primitives[primitiveIndex].resourceIndex == 0u);
		FLOWUI_CHECK(packet.primitives[primitiveIndex].tintEnabled == (primitiveIndex % 2u == 0u));
	}
	FLOWUI_CHECK(packet.primitives[0].bounds.width == 100.0f);
	FLOWUI_CHECK(packet.primitives[4].bounds.width == 20.0f);
	FLOWUI_CHECK(packet.primitives[0].colorRgba8 != packet.primitives[4].colorRgba8);
	textures[4].storageDomainIdentity = 99u;
	FLOWUI_CHECK(!fixture.compile(commands));
	commands[0] = {};
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_TEXT;
	auto empty = fixture.compile(std::span(commands).first(1u));
	FLOWUI_CHECK(empty && empty->packet.view().resources.empty());
	FLOWUI_CHECK(empty->packet.view().primitives.empty());

	textures[4].storageDomainIdentity = 0u;
	textures[1].handle = {10u, 3u};
	textures[2].handle = {11u, 3u};
	for (size_t commandIndex = 0u; commandIndex < 3u; ++commandIndex) {
		commands[commandIndex].commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
		commands[commandIndex].boundingBox = {0, 0, 20, 10};
		commands[commandIndex].renderData.image.imageData = &textures[commandIndex];
	}
	const auto distinct = fixture.compile(std::span(commands).first(3u));
	FLOWUI_CHECK(distinct && distinct->packet.view().resources.size() == 3u);
	for (uint32_t primitiveIndex = 0u; primitiveIndex < 3u; ++primitiveIndex)
		FLOWUI_CHECK(distinct->packet.view().primitives[primitiveIndex].resourceIndex ==
					 primitiveIndex);

	constexpr char text[] = "xy";
	for (const bool textFirst : {false, true}) {
		std::array<Clay_RenderCommand, 4> mixed{commands[0], commands[1], commands[0], {}};
		mixed[3].commandType = CLAY_RENDER_COMMAND_TYPE_TEXT;
		mixed[3].boundingBox = {0, 0, 20, 10};
		mixed[3].renderData.text.stringContents = {2, text, nullptr};
		mixed[3].renderData.text.textColor = {255, 255, 255, 255};
		if (textFirst)
			std::rotate(mixed.begin(), mixed.end() - 1u, mixed.end());
		const int32_t textIndex = textFirst ? 0 : 3;
		InputFieldFrameOverrides overrides{};
		overrides.textColorOverrides.emplace_back(FlowUi::detail::InputFieldTextColorOverride{
			.commandIndex = textIndex, .color = {255, 0, 0, 255}, .ranges = {{0u, 2u}}});
		overrides.textLayoutOverrides.emplace_back(FlowUi::detail::InputFieldTextLayoutOverride{
			.commandIndex = textIndex, .tabWidth = 8u});
		const auto result = fixture.compile(mixed, overrides);
		FLOWUI_CHECK(result && result->packet.view().resources.size() == 3u);
		FLOWUI_CHECK(result->packet.view().primitives.size() == mixed.size());
		for (size_t primitiveIndex = 0u; primitiveIndex < mixed.size(); ++primitiveIndex) {
			const auto& primitive = result->packet.view().primitives[primitiveIndex];
			const auto& resource = result->packet.view().resources[primitive.resourceIndex];
			if (mixed[primitiveIndex].commandType == CLAY_RENDER_COMMAND_TYPE_TEXT) {
				FLOWUI_CHECK(primitive.kind == render::PrimitiveKind::Glyph);
				FLOWUI_CHECK(primitive.resourceIndex == (textFirst ? 0u : 2u));
				FLOWUI_CHECK(primitive.colorRgba8 == 0xff0000ffu);
			} else {
				const auto* texture = static_cast<const FlowUi::TextureRef*>(
					mixed[primitiveIndex].renderData.image.imageData);
				FLOWUI_CHECK(primitive.kind == render::PrimitiveKind::Image);
				FLOWUI_CHECK(resource.texture == texture->handle);
			}
		}
		FLOWUI_CHECK(render::validateRenderPacket(result->packet.view(), fixture.canonicalIndices));
	}
}

void testRawAdmissionResourceAndCoverageFailures() {
	std::array<render::RenderPrimitive, 3> primitives{};
	primitives[0].kind = render::PrimitiveKind::Shape;
	primitives[1].kind = render::PrimitiveKind::Image;
	primitives[1].resourceIndex = 0u;
	primitives[2].kind = render::PrimitiveKind::Glyph;
	primitives[2].resourceIndex = 1u;
	primitives[2].distanceRange = 2.0f;
	std::array<render::ClipInterval, 1> intervals{{{{0.0f, 0.0f, 0.0f, 0.0f}, 0u, 3u}}};
	std::array<uint32_t, 6> validationIndices{};
	std::array<render::PacketResource, 3> resources{{
		{.texture = {}},
		{.texture = {2u, 3u},
		 .logicalLayerCount = 2u,
		 .role = render::PacketResourceRole::GlyphDistanceFieldAtlas},
		{.texture = {2u, 3u},
		 .logicalLayerCount = 2u,
		 .role = render::PacketResourceRole::GlyphDistanceFieldAtlas},
	}};
	render::RenderPacket packet{.primitives = primitives,
								.clipIntervals = intervals,
								.resources = resources,
								.domainIdentity = 1u,
								.window = FlowUi::MainWindowId,
								.frameEpoch = 1u,
								.targetExtent = {64u, 64u}};
	FLOWUI_CHECK(render::admitRenderPacket(packet, validationIndices));
	const auto reject = [&]() { FLOWUI_CHECK(!render::admitRenderPacket(packet, validationIndices)); };
	packet.revision = 2u;
	reject();
	packet.revision = render::renderPacketRevision;
	const auto original = primitives;
	for (const float invalid :
		 {-1.0f, std::numeric_limits<float>::infinity(), std::numeric_limits<float>::quiet_NaN()}) {
		primitives[0].bounds.width = invalid;
		reject();
		primitives = original;
		primitives[0].cornerRadii[0] = invalid;
		reject();
		primitives = original;
		primitives[0].borderWidths[0] = invalid;
		reject();
		primitives = original;
		primitives[2].distanceRange = invalid;
		reject();
		primitives = original;
	}
	primitives[0].bounds = {std::numeric_limits<float>::max(), 0.0f,
							std::numeric_limits<float>::max(), 0.0f};
	reject();
	primitives = original;
	primitives[0].kind = static_cast<render::PrimitiveKind>(255u);
	reject();
	primitives = original;
	primitives[0].samplingFilter = static_cast<render::SamplingFilter>(255u);
	reject();
	primitives = original;
	primitives[0].resourceIndex = 0u;
	reject();
	primitives = original;
	primitives[1].resourceIndex = 3u;
	reject();
	primitives = original;
	primitives[2].resourceIndex = 0u;
	reject();
	primitives = original;
	primitives[2].atlasLayer = 2u;
	reject();
	primitives = original;
	primitives[2].distanceRange = 0.0f;
	reject();
	primitives = original;
	resources[0].texture = {1u, 0u};
	reject();
	resources[0].texture = {};
	resources[0].logicalLayerCount = 2u;
	reject();
	resources[0].logicalLayerCount = 1u;
	resources[0].role = static_cast<render::PacketResourceRole>(255u);
	reject();
	resources[0].role = render::PacketResourceRole::ColorTexture;
	resources[2].logicalLayerCount = 3u;
	reject();
	resources[2].logicalLayerCount = 2u;
	resources[2].role = render::PacketResourceRole::ColorTexture;
	resources[2].logicalLayerCount = 1u;
	reject();
	packet.resources = std::span{resources}.first(2u);
	resources[1].texture = {};
	reject();
	resources[1].texture = {2u, 3u};
	for (const uint32_t invalidCount : {0u, 2u, 4u, std::numeric_limits<uint32_t>::max()}) {
		intervals[0].primitiveCount = invalidCount;
		reject();
	}
	intervals[0].primitiveCount = 3u;
	intervals[0].firstPrimitive = 1u;
	reject();
	intervals[0].firstPrimitive = 0u;
	intervals[0].clip.x = std::numeric_limits<float>::infinity();
	reject();
	intervals[0].clip.x = 0.0f;
	FLOWUI_CHECK(render::admitRenderPacket(packet, validationIndices));
	packet.primitives = {};
	reject();
	packet.clipIntervals = {};
	FLOWUI_CHECK(render::admitRenderPacket(packet, validationIndices));
}

void testRendererHasNoVmaOwnership() {
	std::ifstream source(FLOWUI_UI_RENDERER_SOURCE, std::ios::binary);
	FLOWUI_CHECK(source.good());
	const std::string contents(
		(std::istreambuf_iterator<char>(source)),
		std::istreambuf_iterator<char>());
	FLOWUI_CHECK(contents.find("Clay_") == std::string::npos);
	FLOWUI_CHECK(contents.find("BuildInstancesAndRunsFromClay") == std::string::npos);
	std::ifstream compilerSource(FLOWUI_UI_COMPILER_SOURCE, std::ios::binary);
	FLOWUI_CHECK(compilerSource.good());
	const std::string compilerContents((std::istreambuf_iterator<char>(compilerSource)),
									   std::istreambuf_iterator<char>());
	FLOWUI_CHECK(compilerContents.find("descriptorIndex") == std::string::npos);
	FLOWUI_CHECK(compilerContents.find("vkCmd") == std::string::npos);
	FLOWUI_CHECK(compilerContents.find("VkExtent2D") == std::string::npos);
	FLOWUI_CHECK(compilerContents.find("vmaCreate") == std::string::npos);
	FLOWUI_CHECK(contents.find("vmaCreate") == std::string::npos);
	FLOWUI_CHECK(contents.find("vmaDestroy") == std::string::npos);
	FLOWUI_CHECK(contents.find("VmaAllocation") == std::string::npos);
	FLOWUI_CHECK(contents.find("reserveTextureSlots") == std::string::npos);
	FLOWUI_CHECK(contents.find("uiTextureSlotInfos") == std::string::npos);
	FLOWUI_CHECK(contents.find("vkDeviceWaitIdle") == std::string::npos);

	for (const char* path : {
		FLOWUI_APP_SOURCE,
		FLOWUI_APP_FACADE_SOURCE,
		FLOWUI_IMAGE_MANAGER_SOURCE,
		FLOWUI_ICON_MANAGER_SOURCE,
		FLOWUI_VIEWPORT_MANAGER_SOURCE,
	}) {
		std::ifstream managerSource(path, std::ios::binary);
		FLOWUI_CHECK(managerSource.good());
		const std::string managerContents(
			(std::istreambuf_iterator<char>(managerSource)),
			std::istreambuf_iterator<char>());
		FLOWUI_CHECK(managerContents.find("UiTextureRegistry") == std::string::npos);
		FLOWUI_CHECK(managerContents.find("slotId") == std::string::npos);
	}
}

void test_primitive_antialiasing_configuration() {
	using FlowUi::detail::resolve_primitive_coverage_width_scale;
	const FlowUi::UiConfig defaults{};
	FLOWUI_CHECK(defaults.primitive_antialiasing.enabled);
	FLOWUI_CHECK(resolve_primitive_coverage_width_scale(defaults.primitive_antialiasing).value() == 1.0f);
	for (const float width_scale : {0.125f, 0.5f, 2.0f, 4.0f}) {
		FLOWUI_CHECK(resolve_primitive_coverage_width_scale({.coverage_width_scale = width_scale}).value() == width_scale);
		FLOWUI_CHECK(resolve_primitive_coverage_width_scale({.coverage_width_scale = width_scale, .enabled = false}).value() == 0.0f);
	}
	for (const bool enabled : {false, true}) {
		for (const float invalid_width : {0.0f, -0.0f, -1.0f,
			std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity(),
			std::numeric_limits<float>::quiet_NaN()}) {
			const auto result = resolve_primitive_coverage_width_scale({
				.coverage_width_scale = invalid_width, .enabled = enabled});
			FLOWUI_CHECK(!result.has_value());
			FLOWUI_CHECK(result.error().code == FlowUi::ErrorCode::RendererConfigurationInvalid);
			FLOWUI_CHECK(result.error().site == FlowUi::ErrorSite::RendererInitialize);
		}
	}
}

} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("exact resource interning and compatible append",
			   testExactResourceIndexAndCompatibility);
	runner.run("shared resource layers and seal lifecycle", testSharedResourceLayersAndSealing);
	runner.run("compiler canonical images and empty text",
			   testCompilerInternsRepeatedImagesAndEmptyText);
	runner.run("raw resource and coverage failures", testRawAdmissionResourceAndCoverageFailures);
	runner.run("neutral packet painter order and logical resources",
			   testNeutralPacketPainterOrderAndLogicalResources);
	runner.run("compiler finite values and bounded failures",
			   testCompilerRejectsNonfiniteAndBoundedFailures);
	runner.run("packet target and glyph publication validation",
			   testPacketTargetAndGlyphPublicationValidation);
	runner.run("compiler constructs independently valid packets",
			   testCompilerConstructsIndependentlyValidPackets);
	runner.run("instance capacity growth", testInstanceCapacityGrowth);
	runner.run("bounded text input overflow policies", testBoundedTextInputPolicies);
	runner.run("renderer has no direct VMA ownership", testRendererHasNoVmaOwnership);
	runner.run("startup primitive antialiasing configuration", test_primitive_antialiasing_configuration);
	return runner.finish();
}
