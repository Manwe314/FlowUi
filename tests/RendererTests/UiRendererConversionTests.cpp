#include "FlowUi/Public/TextureRef.hpp"
#include "TestHarness.hpp"

#include <array>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>

#include "FlowUi/Private/inputService/InputFieldRenderOverrides.hpp"
#include "FlowUi/Private/inputService/InputQueue.hpp"
#include "FlowUi/Private/renderer/UiRenderCompiler.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/resourceService/FontCatalogController.hpp"
#include "FlowUi/Private/textLayoutService/TextLayoutService.hpp"
#include "FlowUi/Public/errorManagement/Exception.hpp"
#include <cmath>
#include <cstring>
#include <vector>

namespace {

using FlowUi::detail::growUiInstanceCapacity;
using FlowUi::detail::InputFieldFrameOverrides;
using FlowUi::detail::InputFieldRectOverride;

namespace render = FlowUi::detail::render;

struct ConversionCapacity {
	size_t instances = 0u;
	size_t runs = 0u;
	size_t scissorDepth = 0u;
};

ConversionCapacity measureUiConversionCapacity(const Clay_RenderCommandArray& commands,
											   const InputFieldFrameOverrides& overrides) {
	const auto capacity = render::measureUiPacketCapacity(commands, overrides);
	if (!capacity)
		throw FlowUi::FlowUiException(capacity.error());
	return {capacity->primitives, capacity->primitives, capacity->scissorDepth};
}

struct ConversionResult {
	uint32_t instanceCount = 0u;
	uint32_t runCount = 0u;
	uint32_t textGlyphCount = 0u;
	uint32_t imageCommandCount = 0u;
};

// The old conversion assertions now exercise two independent boundaries: semantic
// compilation and Vulkan packing. This test fixture owns their temporary backing.
ConversionResult buildUiInstancesDirect(
	const Clay_RenderCommandArray& commands, const InputFieldFrameOverrides& overrides,
	VkExtent2D extent, const FlowUi::detail::manager_storage::FontFrameView* fontView,
	float pointsScale, float scaleX, float scaleY, std::span<UiInstance> instances,
	std::span<UiRun> runs, std::span<RectF> scissors,
	std::span<const FlowUi::detail::storage::BindingHotRecord> bindings = {}) {
	const auto capacity = render::measureUiPacketCapacity(commands, overrides);
	if (!capacity)
		throw FlowUi::FlowUiException(capacity.error());
	FlowUi::detail::manager_storage::FontFrameView fallbackFontView{};
	fallbackFontView.atlasTexture = {1u, 1u};
	if (!fontView)
		fontView = &fallbackFontView;
	std::vector<render::RenderPrimitive> primitives(capacity->primitives);
	std::vector<render::ClipInterval> clipIntervals(capacity->clipIntervals);
	std::vector<render::PacketResource> resources(capacity->resources);
	std::vector<render::RenderRect> clipStack(scissors.size());
	FlowUi::detail::text::TextLayoutService textService;
	const auto compiled = render::compileUiPacket(
		commands, overrides, fontView, textService, {extent.width, extent.height}, pointsScale,
		scaleX, scaleY, {primitives, clipIntervals, resources, clipStack}, 1u, 0u, 1u,
		FlowUi::MainWindowId);
	if (!compiled)
		throw FlowUi::FlowUiException(compiled.error());
	uint32_t nativeRunCount = 0u;
	const auto encoded = FlowUi::detail::encodeUiPacket(compiled->packet.view(), bindings,
														instances, runs, &nativeRunCount);
	if (!encoded)
		throw FlowUi::FlowUiException(encoded.error());
	return {static_cast<uint32_t>(compiled->packet.view().primitives.size()), nativeRunCount,
			compiled->textGlyphCount, compiled->imageCommandCount};
}

Clay_RenderCommandArray commandArray(std::span<Clay_RenderCommand> commands) {
	return Clay_RenderCommandArray{
		.capacity = static_cast<int32_t>(commands.size()),
		.length = static_cast<int32_t>(commands.size()),
		.internalArray = commands.data(),
	};
}

void testBoundedDirectConversion() {
	std::array<Clay_RenderCommand, 4> commands{};
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_RECTANGLE;
	commands[0].id = 11u;
	commands[0].boundingBox = Clay_BoundingBox{10.0f, 20.0f, 30.0f, 40.0f};
	commands[0].renderData.rectangle.backgroundColor = Clay_Color{255.0f, 0.0f, 0.0f, 255.0f};
	commands[1].commandType = CLAY_RENDER_COMMAND_TYPE_SCISSOR_START;
	commands[1].boundingBox = Clay_BoundingBox{5.0f, 6.0f, 70.0f, 80.0f};
	commands[2].commandType = CLAY_RENDER_COMMAND_TYPE_BORDER;
	commands[2].id = 22u;
	commands[2].boundingBox = Clay_BoundingBox{12.0f, 22.0f, 32.0f, 42.0f};
	commands[2].renderData.border.color = Clay_Color{0.0f, 255.0f, 0.0f, 255.0f};
	commands[3].commandType = CLAY_RENDER_COMMAND_TYPE_SCISSOR_END;

	InputFieldFrameOverrides overrides{};
	overrides.rects.push_back(InputFieldRectOverride{
		.insertBeforeCommandIndex = 0,
		.boundingBox = Clay_BoundingBox{1.0f, 2.0f, 3.0f, 4.0f},
		.color = Clay_Color{0.0f, 0.0f, 255.0f, 255.0f},
	});
	Clay_RenderCommandArray clayCommands = commandArray(commands);
	const auto capacity = measureUiConversionCapacity(clayCommands, overrides);
	FLOWUI_CHECK(capacity.instances == 3);
	FLOWUI_CHECK(capacity.runs == 3);
	FLOWUI_CHECK(capacity.scissorDepth == 5);

	std::array<UiInstance, 3> instances{};
	std::array<UiRun, 3> runs{};
	std::array<RectF, 5> scissors{};
	const auto built = buildUiInstancesDirect(
		clayCommands, overrides, VkExtent2D{200, 100}, nullptr, 1.0f, 2.0f, 3.0f,
		instances, runs, scissors);
	FLOWUI_CHECK(built.instanceCount == 3);
	FLOWUI_CHECK(built.runCount == 2);
	FLOWUI_CHECK(runs[0].type == UiType::Solid);
	FLOWUI_CHECK(runs[0].firstInstance == 0);
	FLOWUI_CHECK(runs[0].instanceCount == 2);
	FLOWUI_CHECK(runs[1].firstInstance == 2);
	FLOWUI_CHECK(runs[1].instanceCount == 1);
	FLOWUI_CHECK(runs[1].scissor.x == 10.0f);
	FLOWUI_CHECK(runs[1].scissor.y == 18.0f);
	FLOWUI_CHECK(instances[1].x == 20.0f);
	FLOWUI_CHECK(instances[1].y == 60.0f);

	std::array<UiInstance, 2> tooSmall{};
	FLOWUI_CHECK_THROWS(buildUiInstancesDirect(
		clayCommands, overrides, VkExtent2D{200, 100}, nullptr, 1.0f, 1.0f, 1.0f,
		tooSmall, runs, scissors));
}

void testTextFallbackAndEmptyImage() {
	Clay_RenderCommand text{};
	text.commandType = CLAY_RENDER_COMMAND_TYPE_TEXT;
	text.boundingBox = Clay_BoundingBox{2.0f, 3.0f, 20.0f, 10.0f};
	constexpr char bytes[] = "abc";
	text.renderData.text.stringContents = Clay_StringSlice{3, bytes};
	text.renderData.text.textColor = Clay_Color{255.0f, 255.0f, 255.0f, 255.0f};
	std::array textCommands{text};
	Clay_RenderCommandArray textArray = commandArray(textCommands);
	InputFieldFrameOverrides overrides{};
	const auto textCapacity = measureUiConversionCapacity(textArray, overrides);
	std::array<UiInstance, 3> instances{};
	std::array<UiRun, 1> runs{};
	std::array<RectF, 2> scissors{};
	const auto textBuilt = buildUiInstancesDirect(
		textArray, overrides, VkExtent2D{64, 64}, nullptr, 1.0f, 1.0f, 1.0f,
		instances, runs, scissors);
	FLOWUI_CHECK(textCapacity.instances == 3);
	FLOWUI_CHECK(textBuilt.instanceCount == 1);
	FLOWUI_CHECK(textBuilt.runCount == 1);
	FLOWUI_CHECK(textBuilt.textGlyphCount == 1);
	FLOWUI_CHECK(instances[0].type == static_cast<uint32_t>(UiType::Msdf));

	Clay_RenderCommand image{};
	image.commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
	image.boundingBox = Clay_BoundingBox{0.0f, 0.0f, 0.0f, 10.0f};
	std::array imageCommands{image};
	Clay_RenderCommandArray imageArray = commandArray(imageCommands);
	const auto imageBuilt = buildUiInstancesDirect(
		imageArray, overrides, VkExtent2D{64, 64}, nullptr, 1.0f, 1.0f, 1.0f,
		instances, runs, scissors);
	FLOWUI_CHECK(imageBuilt.instanceCount == 0);
	FLOWUI_CHECK(imageBuilt.runCount == 0);
	FLOWUI_CHECK(imageBuilt.imageCommandCount == 1);
}

void testCapacityGrowthAndInvalidInput() {
	constexpr uint64_t oneMiB = 1024ull * 1024ull;
	FLOWUI_CHECK(growUiInstanceCapacity(0, 1, oneMiB) == oneMiB);
	FLOWUI_CHECK(growUiInstanceCapacity(oneMiB, oneMiB, oneMiB) == oneMiB);
	FLOWUI_CHECK(growUiInstanceCapacity(oneMiB, oneMiB + 1, oneMiB) == oneMiB + oneMiB / 2);
	FLOWUI_CHECK(growUiInstanceCapacity(37, 0, oneMiB) == 37);
	FLOWUI_CHECK_THROWS(growUiInstanceCapacity(
		std::numeric_limits<uint64_t>::max() - 1u,
		std::numeric_limits<uint64_t>::max(),
		oneMiB));

	InputFieldFrameOverrides overrides{};
	Clay_RenderCommandArray invalid{.capacity = 0, .length = -1, .internalArray = nullptr};
	FLOWUI_CHECK_THROWS(measureUiConversionCapacity(invalid, overrides));

	Clay_RenderCommand overlay{};
	overlay.commandType = CLAY_RENDER_COMMAND_TYPE_OVERLAY_COLOR_START;
	std::array overlayCommands{overlay};
	Clay_RenderCommandArray overlayArray = commandArray(overlayCommands);
	const auto overlayCapacity = measureUiConversionCapacity(overlayArray, overrides);
	FLOWUI_CHECK(overlayCapacity.instances == 0);
	FLOWUI_CHECK(overlayCapacity.runs == 0);
	std::array<RectF, 2> scissors{};
	const auto overlayBuilt = buildUiInstancesDirect(
		overlayArray, overrides, VkExtent2D{64, 64}, nullptr, 1.0f, 1.0f, 1.0f,
		std::span<UiInstance>{}, std::span<UiRun>{}, scissors);
	FLOWUI_CHECK(overlayBuilt.instanceCount == 0);
	FLOWUI_CHECK(overlayBuilt.runCount == 0);
}

void testLogicalTextureBindingConversion() {
	static_assert(std::is_trivially_copyable_v<FlowUi::TextureRef>);
	FlowUi::TextureRef texture{};
	texture.handle = FlowUi::TextureHandle{1u, 7u};
	texture.sourceWidth = 16;
	texture.sourceHeight = 16;
	Clay_RenderCommand image{};
	image.commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
	image.boundingBox = Clay_BoundingBox{1.0f, 2.0f, 16.0f, 16.0f};
	image.renderData.image.imageData = &texture;
	std::array commands{image};
	InputFieldFrameOverrides overrides{};
	std::array<UiInstance, 1> instances{};
	std::array<UiRun, 1> runs{};
	std::array<RectF, 1> scissors{};
	std::array<FlowUi::detail::storage::BindingHotRecord, 2> bindings{};
	bindings[1] = FlowUi::detail::storage::BindingHotRecord{
		.textureGeneration = 7u,
		.descriptorIndex = 23u,
	};
	const auto built = buildUiInstancesDirect(
		commandArray(commands), overrides, VkExtent2D{64, 64}, nullptr,
		1.0f, 1.0f, 1.0f, instances, runs, scissors, bindings);
	FLOWUI_CHECK(built.instanceCount == 1u);
	FLOWUI_CHECK(instances[0].texIndex == 23u);

	bindings[1].textureGeneration = 8u;
	const auto stale = buildUiInstancesDirect(
		commandArray(commands), overrides, VkExtent2D{64, 64}, nullptr,
		1.0f, 1.0f, 1.0f, instances, runs, scissors, bindings);
	FLOWUI_CHECK(stale.instanceCount == 1u);
	FLOWUI_CHECK(instances[0].texIndex == 0u);

	texture.handle = {};
	texture.skipIfUnavailable = true;
	const auto skipped = buildUiInstancesDirect(
		commandArray(commands), overrides, VkExtent2D{64, 64}, nullptr,
		1.0f, 1.0f, 1.0f, instances, runs, scissors, bindings);
	FLOWUI_CHECK(skipped.instanceCount == 0u);
	FLOWUI_CHECK(skipped.imageCommandCount == 1u);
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
	FlowUi::detail::text::TextLayoutService textService;

	FlowUi::Result<render::CompiledUiPacket> compile(std::span<Clay_RenderCommand> commands,
													 const InputFieldFrameOverrides& overrides = {},
													 float scaleX = 1.0f, float scaleY = 1.0f) {
		FlowUi::detail::manager_storage::FontFrameView fontView{};
		fontView.atlasTexture = {1u, 1u};
		fontView.publicationRevision = 31u;
		return render::compileUiPacket(
			commandArray(commands), overrides, &fontView, textService, {320u, 240u}, 1.0f, scaleX,
			scaleY, {primitives, ranges, resources, clips}, 12u, 31u, 7u, FlowUi::MainWindowId);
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
	FLOWUI_CHECK(render::validateRenderPacket(packet).has_value());
}

void testMalformedPacketRejectedBeforeVulkanWrites() {
	PacketFixture fixture;
	FlowUi::TextureRef texture{.handle = {3u, 2u}};
	std::array<Clay_RenderCommand, 1> commands{};
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
	commands[0].boundingBox = {0.0f, 0.0f, 20.0f, 20.0f};
	commands[0].renderData.image.imageData = &texture;
	texture.storageDomainIdentity = 999u;
	FLOWUI_CHECK(!fixture.compile(commands));
	texture.storageDomainIdentity = 7u;
	auto compiled = fixture.compile(commands);
	FLOWUI_CHECK(compiled.has_value());
	std::array<UiInstance, 1> native{};
	native[0].x = 123.0f;
	std::array<UiRun, 1> nativeRuns{};
	const auto rejects = [&](const render::RenderPacket& packet) {
		FLOWUI_CHECK(!FlowUi::detail::encodeUiPacket(packet, {}, native, nativeRuns));
		FLOWUI_CHECK(native[0].x == 123.0f);
	};
	auto packet = compiled->packet.view();
	packet.revision += 1u;
	rejects(packet);
	packet = compiled->packet.view();
	packet.frameEpoch = 0u;
	rejects(packet);
	packet = compiled->packet.view();
	packet.targetExtent.width = 0u;
	rejects(packet);
	packet = compiled->packet.view();
	const auto original = fixture.primitives[0];
	fixture.primitives[0].bounds.x = std::numeric_limits<float>::quiet_NaN();
	rejects(packet);
	fixture.primitives[0] = original;
	fixture.primitives[0].uv.left = std::numeric_limits<float>::infinity();
	rejects(packet);
	fixture.primitives[0] = original;
	fixture.primitives[0].cornerRadii[0] = -1.0f;
	rejects(packet);
	fixture.primitives[0] = original;
	fixture.primitives[0].resourceIndex = 1u;
	rejects(packet);
	fixture.primitives[0] = original;
	fixture.ranges[0].firstPrimitive = 1u;
	rejects(packet);
	fixture.ranges[0].firstPrimitive = 0u;
	fixture.ranges[0].primitiveCount = std::numeric_limits<uint32_t>::max();
	rejects(packet);
	fixture.ranges[0].primitiveCount = 1u;
	fixture.resources[0].role = render::PacketResourceRole::GlyphDistanceFieldAtlas;
	rejects(packet);
	fixture.resources[0].role = render::PacketResourceRole::ColorTexture;
	fixture.primitives[0].colorRgba8 = 0x100000ffu;
	FLOWUI_CHECK(render::validateRenderPacket(packet));
	fixture.primitives[0] = original;
	fixture.resources[0].texture = {1u, 0u};
	rejects(packet);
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
	FLOWUI_CHECK(!render::validateRenderPacket(packet));
	fixture.primitives[0].atlasLayer = 0u;
	FlowUi::detail::manager_storage::FontFrameView fontView{};
	fontView.publicationRevision = 77u;
	const auto mislabeled = render::compileUiPacket(
		commandArray(commands), {}, &fontView, fixture.textService, {320u, 240u}, 1.0f, 1.0f, 1.0f,
		{fixture.primitives, fixture.ranges, fixture.resources, fixture.clips}, 12u, 31u, 7u,
		FlowUi::MainWindowId);
	FLOWUI_CHECK(!mislabeled);
	FLOWUI_CHECK(mislabeled.error().code == FlowUi::ErrorCode::RendererGenerationStale);
}

void testRangePackingPreservesAllAcceptedFields() {
	std::array<render::RenderPrimitive, 3> primitives{};
	for (auto& primitive : primitives) {
		primitive.bounds = {1.25f, 2.5f, 30.0f, 40.0f};
		primitive.cornerRadii = {1.0f, 2.0f, 3.0f, 4.0f};
		primitive.borderWidths = {5.0f, 6.0f, 7.0f, 8.0f};
		primitive.uv = {0.125f, 0.25f, 0.75f, 0.875f};
		primitive.colorRgba8 = 0x80402010u;
		primitive.border = true;
		primitive.tintEnabled = true;
		primitive.atlasLayer = 1u;
		primitive.distanceRange = 9.0f;
	}
	primitives[0].kind = render::PrimitiveKind::Shape;
	primitives[1].kind = render::PrimitiveKind::Glyph;
	primitives[1].resourceIndex = 1u;
	primitives[2].kind = render::PrimitiveKind::Image;
	primitives[2].resourceIndex = 0u;
	const std::array<render::ClipInterval, 3> ranges{{
		{{0.0f, 0.0f, 64.0f, 64.0f}, 0u, 1u},
		{{1.0f, 2.0f, 30.0f, 40.0f}, 1u, 1u},
		{{3.0f, 4.0f, 20.0f, 30.0f}, 2u, 1u},
	}};
	const std::array<render::PacketResource, 2> resources{{
		{.texture = {2u, 3u}},
		{.texture = {4u, 5u},
		 .logicalLayerCount = 4u,
		 .role = render::PacketResourceRole::GlyphDistanceFieldAtlas},
	}};
	const render::RenderPacket packet{
		.primitives = primitives,
		.clipIntervals = ranges,
		.resources = resources,
		.domainIdentity = 1u,
		.window = FlowUi::MainWindowId,
		.frameEpoch = 3u,
		.targetExtent = {64u, 64u},
	};
	std::array<FlowUi::detail::storage::BindingHotRecord, 3> bindings{};
	bindings[2] = {.textureGeneration = 3u, .descriptorIndex = 17u};
	std::array<UiInstance, 3> encoded{};
	// Native packing must overwrite the entire admitted row, including padding and
	// fallback binding fields; it cannot rely on freshly zeroed destination storage.
	const auto destinationBytes = std::as_writable_bytes(std::span{encoded});
	for (std::byte& byte : destinationBytes)
		byte = std::byte{0xa5};
	std::array<UiRun, 3> encodedRuns{};
	FLOWUI_CHECK(FlowUi::detail::encodeUiPacket(packet, bindings, encoded, encodedRuns));
	UiInstance expectedShape{
		.type = 0u,
		.x = 1.25f,
		.y = 2.5f,
		.w = 30.0f,
		.h = 40.0f,
		.colorRGBA = 0x80402010u,
		.r0 = 1.0f,
		.r1 = 2.0f,
		.r2 = 3.0f,
		.r3 = 4.0f,
		.borderL = 5.0f,
		.borderT = 6.0f,
		.borderR = 7.0f,
		.borderB = 8.0f,
		.solidMode = 1u,
		.uv0x = 0.125f,
		.uv0y = 0.25f,
		.uv1x = 0.75f,
		.uv1y = 0.875f,
		.atlasLayer = 1u,
	};
	auto expectedGlyph = expectedShape;
	expectedGlyph.type = 1u;
	expectedGlyph.r0 = 9.0f;
	auto expectedImage = expectedShape;
	expectedImage.type = 2u;
	expectedImage.texIndex = 17u;
	const std::array expected{expectedShape, expectedGlyph, expectedImage};
	FLOWUI_CHECK(std::memcmp(encoded.data(), expected.data(), sizeof(expected)) == 0);
	FLOWUI_CHECK(encodedRuns[0].firstInstance == 0u);
	FLOWUI_CHECK(encodedRuns[1].firstInstance == 1u);
	FLOWUI_CHECK(encodedRuns[2].firstInstance == 2u);
	FLOWUI_CHECK(encodedRuns[1].scissor.x == 1.0f);
	FLOWUI_CHECK(encodedRuns[2].scissor.h == 30.0f);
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
		FLOWUI_CHECK(render::validateRenderPacket(compiled->packet.view()));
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
		{{}, fixture.ranges, fixture.resources, fixture.clips}, 1u, 0u, 1u, FlowUi::MainWindowId);
	FLOWUI_CHECK(!result);
	FLOWUI_CHECK(result.error().code == FlowUi::ErrorCode::RendererCapacityExceeded);
}

void testCheckedAuthorityAndRawAdmission() {
	static_assert(!std::is_default_constructible_v<render::FinalizedRenderPacket>);
	static_assert(!std::is_constructible_v<render::FinalizedRenderPacket, render::RenderPacket>);
	static_assert(std::is_same_v<decltype(std::declval<render::FinalizedRenderPacket&>().view()),
								 const render::RenderPacket&>);
	std::array<render::RenderPrimitive, 4> primitives{};
	std::array<render::ClipInterval, 1> intervals{};
	std::array<render::PacketResource, 3> resources{};
	const render::PacketTarget target{7u, FlowUi::MainWindowId, 9u, 11u, {64u, 64u}};
	const render::RenderRect clip{0.25f, 0.5f, 63.0f, 62.0f};
#ifndef NDEBUG
	const uint64_t beforeConstruction = render::renderPacketValidationScanCount();
#endif
	render::CheckedPacketBuilder builder(target, primitives, intervals, resources);
	const auto color = builder.appendResource({.texture = {4u, 3u}});
	const auto duplicate = builder.appendResource({.texture = {4u, 3u}});
	const auto atlas =
		builder.appendResource({.texture = {5u, 2u},
								.logicalLayerCount = 2u,
								.role = render::PacketResourceRole::GlyphDistanceFieldAtlas});
	FLOWUI_CHECK(color && duplicate && atlas);
	FLOWUI_CHECK(*color == 0u && *duplicate == 1u && *atlas == 2u);
	render::RenderPrimitive primitive{};
	primitive.bounds = {1.0f, 2.0f, 3.0f, 4.0f};
	FLOWUI_CHECK(builder.append(primitive, clip));
	primitive.kind = render::PrimitiveKind::Image;
	primitive.resourceIndex = *duplicate;
	FLOWUI_CHECK(builder.append(primitive, clip));
	primitive.kind = render::PrimitiveKind::Glyph;
	primitive.resourceIndex = *atlas;
	primitive.distanceRange = 2.0f;
	FLOWUI_CHECK(builder.append(primitive, clip));
	primitive.atlasLayer = 1u;
	FLOWUI_CHECK(builder.append(primitive, clip));
	const auto finalized = builder.finish();
	FLOWUI_CHECK(finalized);
#ifndef NDEBUG
	FLOWUI_CHECK(render::renderPacketValidationScanCount() == beforeConstruction);
#endif
	FLOWUI_CHECK(finalized->view().clipIntervals.size() == 1u);
	FLOWUI_CHECK(finalized->view().clipIntervals[0].primitiveCount == 4u);
	FLOWUI_CHECK(finalized->view().resources.size() == 3u);
	const auto admitted = render::admitRenderPacket(finalized->view());
	FLOWUI_CHECK(admitted);
#ifndef NDEBUG
	FLOWUI_CHECK(render::renderPacketValidationScanCount() == beforeConstruction + 1u);
#endif
	FLOWUI_CHECK(!builder.append(primitive, clip));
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
	FLOWUI_CHECK(render::admitRenderPacket(packet));
	const auto reject = [&]() { FLOWUI_CHECK(!render::admitRenderPacket(packet)); };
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
	FLOWUI_CHECK(render::admitRenderPacket(packet));
	packet.primitives = {};
	reject();
	packet.clipIntervals = {};
	FLOWUI_CHECK(render::admitRenderPacket(packet));
}

void testCheckedCapacityFailureDoesNotFinalize() {
	const render::PacketTarget target{1u, FlowUi::MainWindowId, 1u, 0u, {64u, 64u}};
	std::array<render::RenderPrimitive, 1> primitives{};
	std::array<render::ClipInterval, 1> intervals{};
	std::array<render::PacketResource, 1> resources{};
	const render::RenderRect clip{0.0f, 0.0f, 64.0f, 64.0f};
	render::CheckedPacketBuilder primitiveLimit(target, primitives, intervals, resources);
	FLOWUI_CHECK(primitiveLimit.append({}, clip));
	FLOWUI_CHECK(!primitiveLimit.append({}, clip));
	FLOWUI_CHECK(!primitiveLimit.finish());
	render::CheckedPacketBuilder intervalLimit(target, primitives, {}, resources);
	FLOWUI_CHECK(!intervalLimit.append({}, clip));
	FLOWUI_CHECK(!intervalLimit.finish());
	render::CheckedPacketBuilder resourceLimit(target, primitives, intervals, {});
	FLOWUI_CHECK(!resourceLimit.appendResource({}));
	FLOWUI_CHECK(!resourceLimit.finish());
	render::CheckedPacketBuilder invalidResource(target, primitives, intervals, resources);
	FLOWUI_CHECK(!invalidResource.appendResource({.texture = {1u, 0u}}));
	FLOWUI_CHECK(!invalidResource.finish());
	render::CheckedPacketBuilder validAgain(target, primitives, intervals, resources);
	FLOWUI_CHECK(validAgain.append({}, clip));
	FLOWUI_CHECK(validAgain.finish());
}

void testMixedIntervalsCustomAndNativeRunCapacity() {
	PacketFixture fixture;
	FlowUi::TextureRef texture{.handle = {4u, 3u}};
	std::array<Clay_RenderCommand, 5> commands{};
	commands[0].commandType = CLAY_RENDER_COMMAND_TYPE_RECTANGLE;
	commands[0].boundingBox = {0.0f, 0.0f, 20.0f, 20.0f};
	commands[1].commandType = CLAY_RENDER_COMMAND_TYPE_CUSTOM;
	commands[2].commandType = CLAY_RENDER_COMMAND_TYPE_IMAGE;
	commands[2].boundingBox = commands[0].boundingBox;
	commands[2].renderData.image.imageData = &texture;
	commands[3].commandType = CLAY_RENDER_COMMAND_TYPE_CUSTOM;
	commands[4] = commands[0];
	const auto compiled = fixture.compile(commands);
	FLOWUI_CHECK(compiled);
	FLOWUI_CHECK(compiled->packet.view().clipIntervals.size() == 1u);
	FLOWUI_CHECK(compiled->packet.view().primitives.size() == 3u);
	std::array<UiInstance, 3> native{};
	std::array<UiRun, 3> nativeRuns{};
	uint32_t nativeRunCount = 0u;
	FLOWUI_CHECK(FlowUi::detail::encodeUiPacket(compiled->packet.view(), {}, native, nativeRuns,
												&nativeRunCount));
	FLOWUI_CHECK(nativeRunCount == 3u);
	FLOWUI_CHECK(nativeRuns[0].type == UiType::Solid);
	FLOWUI_CHECK(nativeRuns[1].type == UiType::Textured);
	FLOWUI_CHECK(nativeRuns[2].type == UiType::Solid);
	native[0].x = 123.0f;
	FLOWUI_CHECK(!FlowUi::detail::encodeUiPacket(compiled->packet.view(), {}, native,
												 std::span{nativeRuns}.first(2u), &nativeRunCount));
	FLOWUI_CHECK(native[0].x == 123.0f);
}

void testNativeAtlasTransitionsAndPerGlyphLayers() {
	std::array<render::RenderPrimitive, 5> primitives{};
	std::array<render::ClipInterval, 1> intervals{};
	std::array<render::PacketResource, 3> resources{};
	render::CheckedPacketBuilder builder({1u, FlowUi::MainWindowId, 1u, 0u, {64u, 64u}}, primitives,
										 intervals, resources);
	const auto firstAtlas =
		builder.appendResource({.texture = {7u, 1u},
								.logicalLayerCount = 2u,
								.role = render::PacketResourceRole::GlyphDistanceFieldAtlas});
	const auto secondAtlas =
		builder.appendResource({.texture = {8u, 1u},
								.logicalLayerCount = 2u,
								.role = render::PacketResourceRole::GlyphDistanceFieldAtlas});
	const auto color = builder.appendResource({.texture = {9u, 1u}});
	FLOWUI_CHECK(firstAtlas && secondAtlas && color);
	const render::RenderRect clip{0.0f, 0.0f, 64.0f, 64.0f};
	render::RenderPrimitive primitive{};
	primitive.bounds = {1.0f, 2.0f, 3.0f, 4.0f};
	primitive.uv = {0.25f, 0.125f, 0.5f, 0.75f};
	primitive.colorRgba8 = 0xffabcdefu;
	primitive.kind = render::PrimitiveKind::Glyph;
	primitive.distanceRange = 3.0f;
	primitive.resourceIndex = *firstAtlas;
	FLOWUI_CHECK(builder.append(primitive, clip));
	primitive.atlasLayer = 1u;
	FLOWUI_CHECK(builder.append(primitive, clip));
	primitive.resourceIndex = *secondAtlas;
	FLOWUI_CHECK(builder.append(primitive, clip));
	primitive.kind = render::PrimitiveKind::Image;
	primitive.resourceIndex = *color;
	primitive.samplingFilter = render::SamplingFilter::NearestClamp;
	primitive.tintEnabled = true;
	FLOWUI_CHECK(builder.append(primitive, clip));
	primitive.kind = render::PrimitiveKind::Glyph;
	primitive.resourceIndex = *firstAtlas;
	primitive.atlasLayer = 0u;
	FLOWUI_CHECK(builder.append(primitive, clip));
	const auto finalized = builder.finish();
	FLOWUI_CHECK(finalized);
	std::array<FlowUi::detail::storage::BindingHotRecord, 10> bindings{};
	bindings[9] = {.textureGeneration = 1u, .descriptorIndex = 37u};
	std::array<UiInstance, 5> native{};
	for (std::byte& byte : std::as_writable_bytes(std::span{native}))
		byte = std::byte{0xa5};
	std::array<UiRun, 5> runs{};
	uint32_t runCount = 0u;
	FLOWUI_CHECK(
		FlowUi::detail::encodeUiPacket(finalized->view(), bindings, native, runs, &runCount));
	FLOWUI_CHECK(runCount == 4u);
	FLOWUI_CHECK(runs[0].instanceCount == 2u);
	FLOWUI_CHECK(runs[0].bindingBundleIndex == 1u);
	FLOWUI_CHECK(runs[1].bindingBundleIndex == 2u);
	FLOWUI_CHECK(runs[2].bindingBundleIndex == 0u);
	FLOWUI_CHECK(runs[3].bindingBundleIndex == 1u);
	FLOWUI_CHECK(runs[1].firstInstance == 2u);
	FLOWUI_CHECK(runs[2].firstInstance == 3u);
	FLOWUI_CHECK(runs[3].firstInstance == 4u);
	FLOWUI_CHECK(native[0].atlasLayer == 0u && native[1].atlasLayer == 1u);
	FLOWUI_CHECK(native[2].atlasLayer == 1u && native[4].atlasLayer == 0u);
	FLOWUI_CHECK(native[3].texIndex == 37u && native[3].solidMode == 9u);
	for (size_t primitiveIndex = 0u; primitiveIndex < native.size(); ++primitiveIndex) {
		FLOWUI_CHECK(native[primitiveIndex]._pad0 == 0u);
		FLOWUI_CHECK(native[primitiveIndex].uv0x == 0.25f);
		FLOWUI_CHECK(native[primitiveIndex].uv1y == 0.75f);
		FLOWUI_CHECK(native[primitiveIndex].colorRGBA == 0xffabcdefu);
		if (primitiveIndex != 3u) {
			FLOWUI_CHECK(native[primitiveIndex].texIndex == 0u);
			FLOWUI_CHECK(native[primitiveIndex].r0 == 3.0f);
		}
	}
}

void testMaximumNativeAlternationHasIndependentCapacity() {
	constexpr size_t primitiveCount = 257u;
	std::array<render::RenderPrimitive, primitiveCount> primitives{};
	std::array<render::ClipInterval, 1> intervals{};
	std::array<render::PacketResource, 1> resources{};
	render::CheckedPacketBuilder builder({1u, FlowUi::MainWindowId, 1u, 0u, {64u, 64u}}, primitives,
										 intervals, resources);
	const auto color = builder.appendResource({});
	FLOWUI_CHECK(color);
	for (size_t primitiveIndex = 0u; primitiveIndex < primitiveCount; ++primitiveIndex) {
		render::RenderPrimitive primitive{};
		primitive.bounds = {static_cast<float>(primitiveIndex), 0.0f, 2.0f, 2.0f};
		if (primitiveIndex % 2u != 0u) {
			primitive.kind = render::PrimitiveKind::Image;
			primitive.resourceIndex = *color;
		}
		FLOWUI_CHECK(builder.append(primitive, {0.0f, 0.0f, 64.0f, 64.0f}));
	}
	const auto finalized = builder.finish();
	FLOWUI_CHECK(finalized && finalized->view().clipIntervals.size() == 1u);
	std::array<UiInstance, primitiveCount> native{};
	std::array<UiRun, primitiveCount> runs{};
	uint32_t runCount = 0u;
	FLOWUI_CHECK(FlowUi::detail::encodeUiPacket(finalized->view(), {}, native, runs, &runCount));
	FLOWUI_CHECK(runCount == primitiveCount);
	for (size_t primitiveIndex = 0u; primitiveIndex < primitiveCount; ++primitiveIndex) {
		FLOWUI_CHECK(runs[primitiveIndex].firstInstance == primitiveIndex);
		FLOWUI_CHECK(runs[primitiveIndex].instanceCount == 1u);
	}
	native[0].x = 123.0f;
	runs[0].instanceCount = 77u;
	runCount = 99u;
	FLOWUI_CHECK(!FlowUi::detail::encodeUiPacket(
		finalized->view(), {}, native, std::span{runs}.first(primitiveCount - 1u), &runCount));
	FLOWUI_CHECK(native[0].x == 123.0f);
	FLOWUI_CHECK(runs[0].instanceCount == 77u && runCount == 99u);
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
	runner.run("atlas transitions and per glyph pages",
			   testNativeAtlasTransitionsAndPerGlyphLayers);
	runner.run("maximum alternation native run capacity",
			   testMaximumNativeAlternationHasIndependentCapacity);
	runner.run("checked authority and explicit raw admission", testCheckedAuthorityAndRawAdmission);
	runner.run("raw resource and coverage failures", testRawAdmissionResourceAndCoverageFailures);
	runner.run("checked capacity failure is terminal", testCheckedCapacityFailureDoesNotFinalize);
	runner.run("mixed intervals CUSTOM markers and native capacity",
			   testMixedIntervalsCustomAndNativeRunCapacity);
	runner.run("neutral packet painter order and logical resources",
			   testNeutralPacketPainterOrderAndLogicalResources);
	runner.run("malformed packets before Vulkan writes",
			   testMalformedPacketRejectedBeforeVulkanWrites);
	runner.run("compiler finite values and bounded failures",
			   testCompilerRejectsNonfiniteAndBoundedFailures);
	runner.run("packet target and glyph publication validation",
			   testPacketTargetAndGlyphPublicationValidation);
	runner.run("range packing preserves accepted fields",
			   testRangePackingPreservesAllAcceptedFields);
	runner.run("compiler constructs independently valid packets",
			   testCompilerConstructsIndependentlyValidPackets);
	runner.run("bounded direct renderer conversion", testBoundedDirectConversion);
	runner.run("text fallback and empty image conversion", testTextFallbackAndEmptyImage);
	runner.run("instance capacity growth and invalid input", testCapacityGrowthAndInvalidInput);
	runner.run("logical texture binding direct conversion", testLogicalTextureBindingConversion);
	runner.run("bounded text input overflow policies", testBoundedTextInputPolicies);
	runner.run("renderer has no direct VMA ownership", testRendererHasNoVmaOwnership);
	runner.run("startup primitive antialiasing configuration", test_primitive_antialiasing_configuration);
	return runner.finish();
}
