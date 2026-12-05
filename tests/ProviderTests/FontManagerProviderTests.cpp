#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Private/Core/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/managers/storage/StorageBinding.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/FontAtlas.hpp"
#include "FlowUi/Public/Core/managers/FontManager.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#endif
#include <array>
#include <cstring>
#include <iostream>

namespace FlowUi::detail::font {
/** Test the private manager lifecycle against real storage and Vulkan resources. */
struct FontManagerAccess {
	static void initialize(FontManager& manager, storage::StorageBinding& binding,
						   uint32_t atlasExtent) {
		manager.init(binding, atlasExtent);
	}
	static void destroy(FontManager& manager) noexcept { manager.destroy(); }
	[[nodiscard]] static manager_storage::FontFrameView
	captureFrame(const FontManager& manager, const storage::FrameToken& frame) {
		return manager.frameView(frame);
	}
	[[nodiscard]] static manager_storage::FontCatalogController&
	controller(FontManager& manager) noexcept {
		return *manager.controller_;
	}
};
} // namespace FlowUi::detail::font
namespace {
using namespace FlowUi;
namespace storage = FlowUi::detail::storage;
namespace font = FlowUi::detail::font;
constexpr uint64_t generousBudget = 1ull << 30u;
[[nodiscard]] std::vector<std::byte> fontBytes(uint8_t sample = 128u) {
	font::FontCpuAsset asset;
	asset.atlas.width = asset.atlas.height = 4u;
	asset.atlas.pixels.resize(64u, static_cast<std::byte>(sample));
	font::FontCpuVariant variant;
	variant.name = "publication";
	variant.fontSizePx = 18.0f;
	variant.distanceRange = 6.0f;
	variant.emSize = 1.0f;
	variant.ascender = 0.8f;
	variant.descender = -0.2f;
	variant.lineHeight = 1.2f;
	variant.fallbackGlyphIndex = 99u;
	variant.glyphs.emplace_back(Font::GlyphData{.codepoint = 'A',
												.planeRight = 1.0f,
												.planeTop = 1.0f,
												.imageRight = 4.0f,
												.imageTop = 4.0f,
												.advanceX = 1.0f});
	variant.glyphs.emplace_back(Font::GlyphData{.codepoint = 'A',
												.planeRight = 1.0f,
												.planeTop = 1.0f,
												.imageRight = 4.0f,
												.imageTop = 4.0f,
												.advanceX = 2.0f});
	variant.glyphs.emplace_back(Font::GlyphData{.codepoint = '?',
												.planeRight = 1.0f,
												.planeTop = 1.0f,
												.imageRight = 4.0f,
												.imageTop = 4.0f,
												.advanceX = 1.0f});
	variant.kerningPairs.emplace_back(font::FontKerningPair{'A', 'V', -0.1f});
	variant.kerningPairs.emplace_back(font::FontKerningPair{'A', 'V', -0.2f});
	asset.variants.emplace_back(std::move(variant));
	font::ActiveFontMSDFProvider provider;
	return test::requireValue(provider.encodeBaked(asset));
}
struct Fixture {
	storage::ActiveStorageSystem storageSystem;
	FlowUi::test::ScopedStorageCleanup<storage::ActiveStorageSystem> storageCleanup;
	storage::StorageBinding binding;
	FontManager manager;
	std::vector<std::byte> bytes;
	explicit Fixture(test::HeadlessVulkanFixture& vulkan, uint32_t atlasExtent = 16u)
		: storageSystem(vulkan.resourceOps()), storageCleanup(storageSystem, vulkan),
		  bytes(fontBytes()) {
		storage::StorageConfig config;
		config.cpuSoftBudgetBytes = config.gpuSoftBudgetBytes = generousBudget;
		vulkan.configureStorage(storageSystem);
		storageSystem.initialize(config);
		binding.bind(storageSystem);
		font::FontManagerAccess::initialize(manager, binding, atlasExtent);
	}
	~Fixture() {
		font::FontManagerAccess::destroy(manager);
		binding.detach();
	}
	void constrainCpuBudget() {
		uint64_t minimum = 1u;
		uint64_t maximum = generousBudget;
		while (minimum < maximum) {
			const uint64_t candidate = minimum + (maximum - minimum) / 2u;
			try {
				storageSystem.setBudget(candidate, generousBudget);
				maximum = candidate;
			} catch (const FlowUiException& error) {
				FLOWUI_CHECK(error.error().code == ErrorCode::StorageBudgetExceeded);
				minimum = candidate + 1u;
			}
		}
		storageSystem.setBudget(minimum, generousBudget);
	}
	[[nodiscard]] FontFaceCreateInfo face() const {
		return FontFaceCreateInfo{.name = "publication", .baked_data = bytes};
	}
	[[nodiscard]] FontFamilyCreateInfo family() const {
		FontFamilyCreateInfo request;
		request.faces = {face()};
		return request;
	}
};
void testNumericFamilySelectionAndOwnership(test::HeadlessVulkanFixture& vulkan) {
	std::cout << "FontFamilyRecord size=" << sizeof(detail::manager_storage::FontFamilyRecord)
			  << " alignment=" << alignof(detail::manager_storage::FontFamilyRecord) << '\n';
	Fixture fixture(vulkan);
	std::string runtimeName = "runtime family with retained diagnostic spelling";
	const auto runtimeKey = ResourceKey::fromName(runtimeName);
	auto request = fixture.family();
	request.faces.front().weight = 300u;
	auto heavy = fixture.face();
	heavy.weight = 700u;
	request.faces.emplace_back(heavy);
	heavy.style = FontStyle::Italic;
	request.faces.emplace_back(heavy);
	const auto family = test::requireValue(fixture.manager.createFamily(runtimeKey, request));
	FLOWUI_CHECK(family == 0u);
	runtimeName.assign(runtimeName.size(), 'x');
	constexpr ResourceKey registered{"runtime family with retained diagnostic spelling"};
	FLOWUI_CHECK(test::requireValue(fixture.manager.getFamilyId(registered)) == family);
	FLOWUI_CHECK(test::requireValue(fixture.manager.resolveFont(registered, 500u)) == 0u);
	FLOWUI_CHECK(test::requireValue(fixture.manager.resolveFont(registered, 600u)) == 1u);
	FLOWUI_CHECK(
		test::requireValue(fixture.manager.resolveFont(registered, 400u, FontStyle::Italic)) == 2u);
	FLOWUI_CHECK(test::requireValue(fixture.manager.resolveFont(registered, 400u,
																static_cast<FontStyle>(2))) == 0u);
	FLOWUI_CHECK(!fixture.manager.createFamily(registered, request));
	auto& controller = font::FontManagerAccess::controller(fixture.manager);
	const detail::manager_storage::FontFrameView frozen{.families = &controller.families,
														.familyCount = controller.families.size()};
	FLOWUI_CHECK(frozen.resolve(registered, 600u, FontStyle::Normal) == 1u);
	FLOWUI_CHECK(frozen.resolve(registered, 400u, FontStyle::Italic) == 2u);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(controller.families.front().key.debugName ==
				 "runtime family with retained diagnostic spelling");
	auto collision = ResourceKey::fromName("unregistered family collision");
	collision.value = registered.value;
	FLOWUI_CHECK(!fixture.manager.getFamilyId(collision));
	FLOWUI_CHECK(!fixture.manager.createFamily(collision, request));
#else
	FLOWUI_CHECK(test::requireValue(fixture.manager.getFamilyId(ResourceKey::fromValue(
					 registered.value, ResourceKeyFormatVersion))) == family);
#endif
#if FLOW_UI_DEV_MODE
	devSystems::DevErrorMonitoring monitoring{};
#endif
	const auto familyCount = controller.familyIdByName.size();
	FLOWUI_CHECK(test::requireValue(fixture.manager.resolveFont("missing-family")) == 0u);
	FLOWUI_CHECK(test::requireValue(fixture.manager.getFamilyId("missing-family")) == UINT32_MAX);
	FLOWUI_CHECK(controller.familyIdByName.size() == familyCount);
	const auto wrongDomain =
		fixture.manager.resolveFont(registered.withDomain(ResourceDomain::Icon));
	FLOWUI_CHECK(!wrongDomain && wrongDomain.error().code == ErrorCode::ResourceKindMismatch);
	const auto wrongWindow = fixture.manager.getFamilyId(registered.inWindow(7u));
	FLOWUI_CHECK(!wrongWindow && wrongWindow.error().code == ErrorCode::ResourceWindowMismatch);
	FLOWUI_CHECK(!fixture.manager.getFamilyId(ResourceKey{}));
	FontFamilyCreateInfo emptyFamily{.faces = {}};
	FLOWUI_CHECK(fixture.manager.createFamily("empty-family", emptyFamily));
	FLOWUI_CHECK(test::requireValue(fixture.manager.resolveFont("empty-family")) == 0u);
#if FLOW_UI_DEV_MODE
	if (monitoring.config().level != devSystems::DevErrorCaptureLevel::Disabled) {
		const auto evidence = monitoring.resourceRequestSnapshot();
		FLOWUI_CHECK(evidence.size() == 2u);
		FLOWUI_CHECK(evidence[0].requestedName == "missing-family");
		FLOWUI_CHECK(evidence[1].requestedName == "empty-family");
		FLOWUI_CHECK(evidence[0].key.domain == ResourceDomain::Font);
		FLOWUI_CHECK(evidence[0].key.window == InvalidWindowId);
		FLOWUI_CHECK(evidence[0].qualifiers == "weight=400;style=0");
		FLOWUI_CHECK(evidence[0].occurrence != evidence[1].occurrence);
	}
#endif
}

void testUploadAndMapRollback(test::HeadlessVulkanFixture& vulkan) {
	Fixture fixture(vulkan);
	auto& controller = font::FontManagerAccess::controller(fixture.manager);
	const uint64_t initialRevision = controller.catalogRevision;
	fixture.storageSystem.setBudget(generousBudget, 1u);
	const auto failed = fixture.manager.createFamily("fixture", fixture.family());
	FLOWUI_CHECK(!failed && failed.error().code == ErrorCode::StorageBudgetExceeded);
	FLOWUI_CHECK(controller.fonts.empty() && controller.fontIdByName.empty() &&
				 controller.fontIndexById.empty());
	FLOWUI_CHECK(controller.families.empty() && controller.familyIdByName.empty() &&
				 controller.nextFontId == 0u);
	FLOWUI_CHECK(controller.atlasLayerPixels.empty() &&
				 controller.catalogRevision == initialRevision);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(controller.dev_atlas_layers.empty());
#endif
	fixture.storageSystem.setBudget(generousBudget, generousBudget);
	const auto family =
		test::requireValue(fixture.manager.createFamily("fixture", fixture.family()));
	FLOWUI_CHECK(family == 0u && controller.nextFontId == 1u);
	const auto* face = fixture.manager.getFontById(0u);
	FLOWUI_CHECK(face && face->id == 0u && face->sourceAtlasWidth == 4u && face->atlasWidth == 16u);
	FLOWUI_CHECK(face->defaultVariant()->fallbackGlyphIndex == 0u);
	FLOWUI_CHECK(face->defaultVariant()->unicodeToGlyphIndex.at('A') == 0u);
	FLOWUI_CHECK(face->defaultVariant()->kerningAdvance('A', 'V') == -0.2f);
	const uint64_t revision = controller.catalogRevision;
	(void)fixture.storageSystem.intern("flowui.font.atlas.layer");
	fixture.constrainCpuBudget();
	const auto failedAdd = fixture.manager.addFamilyFace(family, fixture.face());
	FLOWUI_CHECK(!failedAdd && failedAdd.error().code == ErrorCode::StorageBudgetExceeded);
	FLOWUI_CHECK(controller.fonts.size() == 1u && controller.nextFontId == 1u);
	FLOWUI_CHECK(controller.fontIdByName.size() == 1u && controller.fontIndexById.size() == 1u);
	FLOWUI_CHECK(controller.families.front().faces.size() == 1u &&
				 controller.atlasLayerPixels.size() == 1u);
	FLOWUI_CHECK(controller.catalogRevision == revision && fixture.manager.getFontById(0u) == face);
	fixture.storageSystem.setBudget(generousBudget, generousBudget);
	FLOWUI_CHECK(test::requireValue(fixture.manager.addFamilyFace(family, fixture.face())) == 1u);
}
void testFamilyRollbackAndBorrowedPrecedence(test::HeadlessVulkanFixture& vulkan) {
	Fixture fixture(vulkan);
	auto& controller = font::FontManagerAccess::controller(fixture.manager);
	const auto family =
		test::requireValue(fixture.manager.createFamily("fixture", fixture.family()));
	const auto* originalFace = fixture.manager.getFontById(0u);
	const uint64_t revision = controller.catalogRevision;
	const std::array invalidBytes{std::byte{1}, std::byte{2}};
	auto request = fixture.family();
	request.faces.emplace_back(FontFaceCreateInfo{.baked_data = invalidBytes});
	const auto failed = fixture.manager.createFamily("failure", request);
	FLOWUI_CHECK(!failed);
	FLOWUI_CHECK(controller.families.size() == 1u && controller.familyIdByName.size() == 1u);
	FLOWUI_CHECK(controller.fonts.size() == 1u && controller.fontIndexById.size() == 1u &&
				 controller.fontIdByName.size() == 1u);
	FLOWUI_CHECK(controller.nextFontId == 1u && controller.atlasLayerPixels.size() == 1u);
	FLOWUI_CHECK(controller.catalogRevision == revision &&
				 fixture.manager.getFontById(0u) == originalFace);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(controller.dev_atlas_layers.size() == 1u);
#endif
	auto borrowed = fixture.face();
	borrowed.path = "this-file-must-not-be-read.ttf";
	FLOWUI_CHECK(test::requireValue(fixture.manager.addFamilyFace(family, borrowed)) == 1u);
	FLOWUI_CHECK(originalFace->defaultVariant()->glyphs.front().advanceX == 1.0f);
}
void testFamilyFailureAfterAtlasGrowth(test::HeadlessVulkanFixture& vulkan) {
	Fixture fixture(vulkan);
	auto& controller = font::FontManagerAccess::controller(fixture.manager);
	const auto family =
		test::requireValue(fixture.manager.createFamily("fixture", fixture.family()));
	const auto initialCapacity = controller.borrowedAtlas.layersCapacity;
	for (uint32_t layerIndex = 1u; layerIndex < initialCapacity; ++layerIndex)
		FLOWUI_CHECK(fixture.manager.addFamilyFace(family, fixture.face()));
	const auto* originalFace = fixture.manager.getFontById(0u);
	const auto originalImage = controller.atlasImage;
	const auto revision = controller.catalogRevision;
	const auto originalPixels = controller.atlasLayerPixels.front();
	const std::array invalidBytes{std::byte{1}, std::byte{2}};
	auto request = fixture.family();
	request.faces.emplace_back(FontFaceCreateInfo{.baked_data = invalidBytes});
	FLOWUI_CHECK(!fixture.manager.createFamily("growth-failure", request));
	FLOWUI_CHECK(controller.nextFontId == initialCapacity &&
				 controller.fonts.size() == initialCapacity);
	FLOWUI_CHECK(controller.atlasLayerPixels.size() == initialCapacity &&
				 controller.families.size() == 1u);
	FLOWUI_CHECK(fixture.manager.getFontById(0u) == originalFace &&
				 controller.atlasLayerPixels.front() == originalPixels);
	FLOWUI_CHECK(controller.atlasImage != originalImage && controller.catalogRevision > revision);
	FLOWUI_CHECK(controller.borrowedAtlas.layersUsed == initialCapacity);
	FLOWUI_CHECK(fixture.storageSystem.nativeImage(controller.atlasImage).nativeImage != 0u);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(controller.dev_atlas_layers.size() == initialCapacity);
	FLOWUI_CHECK(controller.dev_atlas_layers.front().texture);
#endif
	// Native atlas growth retains its new image and invalidates old inspection borrows;
	// rolling back logical faces cannot silently restore obsolete resource identities.
	FLOWUI_CHECK(test::requireValue(fixture.manager.addFamilyFace(family, fixture.face())) ==
				 initialCapacity);
}

void testManagedGlyphExportAndNeutralAtlas(test::HeadlessVulkanFixture& vulkan) {
	Fixture fixture(vulkan);
	const auto family =
		test::requireValue(fixture.manager.createFamily("fixture", fixture.family()));
	auto& controller = font::FontManagerAccess::controller(fixture.manager);
	const auto catalogue = test::requireValue(fixture.manager.glyphCatalogue(0u));
	FLOWUI_CHECK(catalogue.size() == 3u);
	FLOWUI_CHECK(catalogue.front().reference.catalogueIndex == 0u);
	FLOWUI_CHECK(catalogue.front().reference.faceGeneration != 0u);
	FLOWUI_CHECK(catalogue[1].metrics.advanceX == 2.0f);
	const auto firstGlyph = test::requireValue(fixture.manager.managedGlyph(0u, 0u));
	FLOWUI_CHECK(firstGlyph.reference == catalogue.front().reference);
	FLOWUI_CHECK(!fixture.manager.managedGlyph(0u, UINT32_MAX));
	FLOWUI_CHECK(!fixture.manager.glyphCatalogue(100u));
	const auto publication = test::requireValue(fixture.manager.getAtlasResource());
	const auto native = test::requireValue(FlowUi::vulkan::fontAtlasResource(fixture.manager));
	FLOWUI_CHECK(publication.width == 16u && publication.layersUsed == 1u);
	FLOWUI_CHECK(native.image ==
				 fixture.storageSystem.nativeImage(controller.atlasImage).nativeImage);
	FLOWUI_CHECK(native.view ==
				 fixture.storageSystem.nativeImageView(controller.atlasView).nativeImageView);
	FLOWUI_CHECK(native.sampler ==
				 fixture.storageSystem.nativeSampler(controller.atlasSampler).nativeSampler);
	FLOWUI_CHECK(native.bindingRevision == publication.bindingRevision);
	const auto originalReference = catalogue.front().reference;
	for (uint32_t layer = 1u; layer <= publication.layersCapacity; ++layer)
		FLOWUI_CHECK(fixture.manager.addFamilyFace(family, fixture.face()));
	FLOWUI_CHECK(controller.borrowedAtlas.bindingRevision > publication.bindingRevision);
	FLOWUI_CHECK(test::requireValue(fixture.manager.managedGlyph(0u, 0u)).reference ==
				 originalReference);
	FlowUi::detail::manager_storage::FontFrameView frame{.fonts = &controller.fonts,
														 .fontCount = controller.fonts.size(),
														 .atlas = controller.borrowedAtlas};
	FLOWUI_CHECK(frame.managedGlyph(originalReference));
	auto stale = originalReference;
	++stale.metricsRevision;
	FLOWUI_CHECK(!frame.managedGlyph(stale));
	stale = originalReference;
	++stale.faceGeneration;
	FLOWUI_CHECK(!frame.managedGlyph(stale));
	stale = originalReference;
	stale.catalogueIndex = UINT32_MAX;
	FLOWUI_CHECK(!frame.managedGlyph(stale));
	Fixture other(vulkan);
	FLOWUI_CHECK(other.manager.createFamily("fixture", other.family()));
	FLOWUI_CHECK(test::requireValue(other.manager.managedGlyph(0u, 0u)).reference.faceGeneration !=
				 originalReference.faceGeneration);
}

[[nodiscard]] std::vector<uint8_t> readAtlasLayer(test::HeadlessVulkanFixture& vulkan,
												  storage::ActiveStorageSystem& storageSystem,
												  TextureHandle texture, uint32_t layer) {
	const auto source = test::requireValue(storageSystem.nativeTextureSource(texture));
	FLOWUI_CHECK(layer < source.viewDesc.arrayLayerCount);
	FLOWUI_CHECK(source.nativeAccess.layout == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
	const uint64_t byteCount =
		static_cast<uint64_t>(source.imageDesc.width) * source.imageDesc.height * 4u;
	auto readback = test::requireValue(
		vulkan.resourceOps().createBuffer({.size = byteCount,
										   .usage = storage::BufferUsage::TransferDestination,
										   .memory = storage::MemoryPreference::HostVisible,
										   .access = storage::AccessMode::CpuAndGpuWrite,
										   .persistentlyMapped = true}));
	struct CommandOwner {
		VkDevice device;
		VkCommandPool pool = VK_NULL_HANDLE;
		VkFence fence = VK_NULL_HANDLE;
		~CommandOwner() noexcept {
			if (fence)
				vkDestroyFence(device, fence, nullptr);
			if (pool)
				vkDestroyCommandPool(device, pool, nullptr);
		}
	} commands{vulkan.context().device};
	VkCommandPoolCreateInfo poolInfo{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
	poolInfo.queueFamilyIndex = vulkan.context().graphicsQFamily;
	FLOWUI_CHECK(vkCreateCommandPool(commands.device, &poolInfo, nullptr, &commands.pool) ==
				 VK_SUCCESS);
	VkCommandBufferAllocateInfo allocation{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
	allocation.commandPool = commands.pool;
	allocation.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
	allocation.commandBufferCount = 1u;
	VkCommandBuffer commandBuffer = VK_NULL_HANDLE;
	FLOWUI_CHECK(vkAllocateCommandBuffers(commands.device, &allocation, &commandBuffer) ==
				 VK_SUCCESS);
	VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
	begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	FLOWUI_CHECK(vkBeginCommandBuffer(commandBuffer, &begin) == VK_SUCCESS);
	VkImageMemoryBarrier imageBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
	imageBarrier.srcAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT;
	imageBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	imageBarrier.oldLayout = source.nativeAccess.layout;
	imageBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	imageBarrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	imageBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
	imageBarrier.image = source.nativeAccess.image;
	imageBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, 1u,
									 source.viewDesc.baseArrayLayer + layer, 1u};
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT,
						 VK_PIPELINE_STAGE_TRANSFER_BIT, 0u, 0u, nullptr, 0u, nullptr, 1u,
						 &imageBarrier);
	VkBufferImageCopy copy{};
	copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0u, source.viewDesc.baseArrayLayer + layer,
							 1u};
	copy.imageExtent = {source.imageDesc.width, source.imageDesc.height, 1u};
	vkCmdCopyImageToBuffer(commandBuffer, source.nativeAccess.image,
						   VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
						   vulkan.resourceOps().bufferHandle(readback), 1u, &copy);
	imageBarrier.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	imageBarrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
	imageBarrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
	imageBarrier.newLayout = source.nativeAccess.layout;
	VkMemoryBarrier hostBarrier{VK_STRUCTURE_TYPE_MEMORY_BARRIER};
	hostBarrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	hostBarrier.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
	vkCmdPipelineBarrier(commandBuffer, VK_PIPELINE_STAGE_TRANSFER_BIT,
						 VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0u, 1u,
						 &hostBarrier, 0u, nullptr, 1u, &imageBarrier);
	FLOWUI_CHECK(vkEndCommandBuffer(commandBuffer) == VK_SUCCESS);
	VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
	FLOWUI_CHECK(vkCreateFence(commands.device, &fenceInfo, nullptr, &commands.fence) ==
				 VK_SUCCESS);
	VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submit.commandBufferCount = 1u;
	submit.pCommandBuffers = &commandBuffer;
	FLOWUI_CHECK(vkQueueSubmit(vulkan.context().graphicsQ, 1u, &submit, commands.fence) ==
				 VK_SUCCESS);
	FLOWUI_CHECK(vkWaitForFences(commands.device, 1u, &commands.fence, VK_TRUE, 5'000'000'000u) ==
				 VK_SUCCESS);
	const auto nativeBuffer = vulkan.resourceOps().nativeView(readback);
	FLOWUI_CHECK(vmaInvalidateAllocation(nativeBuffer.allocator, nativeBuffer.allocation, 0u,
										 byteCount) == VK_SUCCESS);
	const auto mapped = vulkan.resourceOps().mappedBytes(readback);
	FLOWUI_CHECK(mapped.size() >= byteCount);
	std::vector<uint8_t> pixels(static_cast<size_t>(byteCount));
	std::memcpy(pixels.data(), mapped.data(), pixels.size());
	return pixels;
}

void testRetainedAtlasAppendWithinCapacityCopiesBacking(test::HeadlessVulkanFixture& vulkan) {
	Fixture fixture(vulkan);
	const auto family =
		test::requireValue(fixture.manager.createFamily("fixture", fixture.family()));
	fixture.storageSystem.flushUploads();
	auto& controller = font::FontManagerAccess::controller(fixture.manager);
	const auto oldImage = controller.atlasImage;
	const auto oldTexture = controller.atlasTexture;
	const auto oldCapacity = controller.borrowedAtlas.layersCapacity;
	const auto oldBindingRevision = controller.borrowedAtlas.bindingRevision;
	FLOWUI_CHECK(controller.borrowedAtlas.layersUsed == 1u && oldCapacity > 1u);
	const auto frozen = test::requireValue(fixture.storageSystem.snapshotTexture(oldTexture));
	FLOWUI_CHECK(fixture.storageSystem.imageSnapshotPinned(oldImage));
	const auto frozenPixels = readAtlasLayer(vulkan, fixture.storageSystem, frozen, 0u);
	FLOWUI_CHECK(frozenPixels == controller.atlasLayerPixels[0]);
	const auto contrastingBytes = fontBytes(241u);
	auto additionalFace = fixture.face();
	additionalFace.baked_data = contrastingBytes;
	FLOWUI_CHECK(test::requireValue(fixture.manager.addFamilyFace(family, additionalFace)) == 1u);
	FLOWUI_CHECK(controller.atlasImage != oldImage && controller.atlasTexture != oldTexture);
	FLOWUI_CHECK(controller.borrowedAtlas.layersCapacity == oldCapacity);
	FLOWUI_CHECK(controller.borrowedAtlas.layersUsed == 2u);
	FLOWUI_CHECK(controller.borrowedAtlas.bindingRevision > oldBindingRevision);
	FLOWUI_CHECK(fixture.storageSystem.imageSnapshotPinned(oldImage));
	FLOWUI_CHECK(!fixture.storageSystem.imageSnapshotPinned(controller.atlasImage));
	fixture.storageSystem.flushUploads();
	const auto retainedSource =
		test::requireValue(fixture.storageSystem.nativeTextureSource(frozen));
	FLOWUI_CHECK(retainedSource.image == oldImage &&
				 retainedSource.state == storage::ResourceState::Ready);
	FLOWUI_CHECK(readAtlasLayer(vulkan, fixture.storageSystem, frozen, 0u) == frozenPixels);
	FLOWUI_CHECK(readAtlasLayer(vulkan, fixture.storageSystem, controller.atlasTexture, 0u) ==
				 frozenPixels);
	const auto freshPixels =
		readAtlasLayer(vulkan, fixture.storageSystem, controller.atlasTexture, 1u);
	FLOWUI_CHECK(freshPixels == controller.atlasLayerPixels[1] && freshPixels != frozenPixels);
	fixture.storageSystem.releaseAnonymousTexture(frozen);
	fixture.storageSystem.collect();
	FLOWUI_CHECK(!fixture.storageSystem.validateHandle(storage::ResourceKind::GpuImage,
													   oldImage.index, oldImage.generation));
}

void testCapturedAtlasAliasSurvivesFontPublicationReplacement(test::HeadlessVulkanFixture& vulkan) {
	for (const bool frozenCopyOnWrite : {false, true}) {
		Fixture fixture(vulkan);
		const auto family =
			test::requireValue(fixture.manager.createFamily("fixture", fixture.family()));
		auto& controller = font::FontManagerAccess::controller(fixture.manager);
		if (!frozenCopyOnWrite)
			for (uint32_t layer = 1u; layer < controller.borrowedAtlas.layersCapacity; ++layer)
				FLOWUI_CHECK(fixture.manager.addFamilyFace(family, fixture.face()));
		fixture.storageSystem.flushUploads();
		fixture.storageSystem.registerWindow(1u, {.framesInFlight = 2u,
												  .initialTextureBindings = 1u,
												  .maxTextureBindings = 4u,
												  .transientBytesPerFrame = 1024u,
												  .transientBytesPerWorker = 256u});
		const auto frame =
			fixture.storageSystem.beginFrame(1u, {.frameSlot = 0u, .frameNumber = 1u});
		const auto oldImage = controller.atlasImage;
		const auto oldView = controller.atlasView;
		const auto oldTexture = controller.atlasTexture;
		const auto oldLayerCount = controller.borrowedAtlas.layersUsed;
		TextureHandle frozen{};
		if (frozenCopyOnWrite)
			frozen = test::requireValue(fixture.storageSystem.snapshotTexture(oldTexture));
		TextureHandle capturedAlias{};
		{
			const auto captured = font::FontManagerAccess::captureFrame(fixture.manager, frame);
			capturedAlias = captured.atlasTexture;
			FLOWUI_CHECK(capturedAlias && capturedAlias != oldTexture);
			FLOWUI_CHECK(captured.atlasImage == oldImage && captured.atlasView == oldView);
			const auto originalPixels =
				readAtlasLayer(vulkan, fixture.storageSystem, capturedAlias, 0u);
			FLOWUI_CHECK(fixture.manager.addFamilyFace(family, fixture.face()));
			FLOWUI_CHECK(controller.atlasImage != oldImage &&
						 controller.atlasTexture != oldTexture);
			FLOWUI_CHECK(captured.atlas.layersUsed == oldLayerCount &&
						 captured.fontCount == oldLayerCount);
			FLOWUI_CHECK(captured.publicationRevision != controller.catalogRevision);
			const auto source =
				test::requireValue(fixture.storageSystem.nativeTextureSource(capturedAlias));
			FLOWUI_CHECK(source.image == oldImage && source.imageView == oldView);
			FLOWUI_CHECK(source.sampler == captured.atlasSampler &&
						 source.state == storage::ResourceState::Ready);
			const std::array exactUses{storage::useOf(capturedAlias),
									   storage::useOf(source.imageView),
									   storage::useOf(source.sampler)};
			fixture.storageSystem.trackUses(frame, exactUses);
			fixture.storageSystem.flushUploads();
			FLOWUI_CHECK(readAtlasLayer(vulkan, fixture.storageSystem, capturedAlias, 0u) ==
						 originalPixels);
			FLOWUI_CHECK(readAtlasLayer(vulkan, fixture.storageSystem, controller.atlasTexture,
										0u) == originalPixels);
		}
		controller.collectCaptureGenerations();
		FLOWUI_CHECK(!fixture.storageSystem.nativeTextureSource(capturedAlias));
		FLOWUI_CHECK(fixture.storageSystem.validateHandle(storage::ResourceKind::GpuImage,
														  oldImage.index, oldImage.generation));
		if (frozen)
			fixture.storageSystem.releaseAnonymousTexture(frozen);
		fixture.storageSystem.cancelFrame(frame);
		fixture.storageSystem.collect();
		FLOWUI_CHECK(!fixture.storageSystem.validateHandle(storage::ResourceKind::GpuImage,
														   oldImage.index, oldImage.generation));
	}
}

void testCaptureReuseAndGenerationAdmission(test::HeadlessVulkanFixture& vulkan) {
	Fixture fixture(vulkan);
	const auto family =
		test::requireValue(fixture.manager.createFamily("capture-reuse", fixture.family()));
	auto& controller = font::FontManagerAccess::controller(fixture.manager);
	fixture.storageSystem.flushUploads();
	fixture.storageSystem.registerWindow(1u, {.framesInFlight = 2u,
											  .initialTextureBindings = 1u,
											  .maxTextureBindings = 4u,
											  .transientBytesPerFrame = 4096u,
											  .transientBytesPerWorker = 256u});
	const auto frame = fixture.storageSystem.beginFrame(1u, {.frameSlot = 0u, .frameNumber = 1u});
	const auto generationCreations = controller.captureGenerationCreations;
	TextureHandle alias{};
	for (uint32_t captureIndex = 0; captureIndex < 100u; ++captureIndex) {
		auto captured = font::FontManagerAccess::captureFrame(fixture.manager, frame);
		if (captureIndex == 0u)
			alias = captured.atlasTexture;
		FLOWUI_CHECK(captured.atlasTexture == alias);
		FLOWUI_CHECK(controller.currentCaptureGeneration->activeCaptures == 1u);
		auto moved = std::move(captured);
		FLOWUI_CHECK(!captured.atlasPublication.texture());
		FLOWUI_CHECK(moved.atlasTexture == alias);
		FLOWUI_CHECK(controller.currentCaptureGeneration->activeCaptures == 1u);
		auto second = font::FontManagerAccess::captureFrame(fixture.manager, frame);
		FLOWUI_CHECK(controller.currentCaptureGeneration->activeCaptures == 2u);
		second = std::move(moved);
		FLOWUI_CHECK(controller.currentCaptureGeneration->activeCaptures == 1u);
	}
	FLOWUI_CHECK(controller.captureGenerationCreations == generationCreations);
	FLOWUI_CHECK(controller.captureCount == 200u);
	FLOWUI_CHECK(controller.currentCaptureGeneration->activeCaptures == 0u);
	controller.currentCaptureGeneration->activeCaptures = std::numeric_limits<uint64_t>::max();
	const auto overflow = controller.captureAtlas();
	FLOWUI_CHECK(!overflow && overflow.error().code == ErrorCode::StorageCapacityExceeded);
	controller.currentCaptureGeneration->activeCaptures = 0u;

	controller.captureGenerationLimit = 2u;
	{
		auto oldCapture = font::FontManagerAccess::captureFrame(fixture.manager, frame);
		const auto frozen =
			test::requireValue(fixture.storageSystem.snapshotTexture(controller.atlasTexture));
		FLOWUI_CHECK(fixture.manager.addFamilyFace(family, fixture.face()));
		fixture.storageSystem.releaseAnonymousTexture(frozen);
		FLOWUI_CHECK(controller.retiredCaptureGenerations.size() == 1u);
		const auto newFrozen =
			test::requireValue(fixture.storageSystem.snapshotTexture(controller.atlasTexture));
		const auto currentImage = controller.atlasImage;
		const auto currentView = controller.atlasView;
		const auto currentTexture = controller.atlasTexture;
		const auto currentLayerCount = controller.borrowedAtlas.layersUsed;
		const auto currentFontCount = controller.fonts.size();
		const auto rejected = fixture.manager.addFamilyFace(family, fixture.face());
		FLOWUI_CHECK(!rejected && rejected.error().code == ErrorCode::StorageCapacityExceeded);
		FLOWUI_CHECK(controller.atlasImage == currentImage && controller.atlasView == currentView);
		FLOWUI_CHECK(controller.atlasTexture == currentTexture);
		FLOWUI_CHECK(controller.borrowedAtlas.layersUsed == currentLayerCount);
		FLOWUI_CHECK(controller.fonts.size() == currentFontCount);
		FLOWUI_CHECK(fixture.storageSystem.nativeTextureSource(oldCapture.atlasTexture));
		fixture.storageSystem.releaseAnonymousTexture(newFrozen);
	}
	controller.collectCaptureGenerations();
	FLOWUI_CHECK(controller.retiredCaptureGenerations.empty());
	fixture.storageSystem.cancelFrame(frame);
	fixture.storageSystem.flushUploads();
	fixture.storageSystem.collect();
}

void testRuntimeBakingPolicy(test::HeadlessVulkanFixture& vulkan) {
	Fixture fixture(vulkan, 512u);
	const auto family =
		test::requireValue(fixture.manager.createFamily("fixture", fixture.family()));
	FontFaceCreateInfo request;
	request.path =
		std::filesystem::path(FLOWUI_PROVIDER_ASSET_DIRECTORY) / "Inter-VariableFont_opsz,wght.ttf";
	request.name = "runtime-provider";
	request.pixelSize = 18.0f;
	const auto result = fixture.manager.addFamilyFace(family, request);
#if defined(FLOWUI_RUNTIME_FONT_BAKING)
	FLOWUI_CHECK(result && *result == 1u);
	const auto* face = fixture.manager.getFontById(*result);
	FLOWUI_CHECK(face && face->sourceAtlasWidth == 512u && face->sourceAtlasHeight == 512u);
	FLOWUI_CHECK(face->defaultVariant()->fontSizePx == 18.0f);
	FLOWUI_CHECK(face->defaultVariant()->distanceRange == 6.0f);
#else
	FLOWUI_CHECK(!result && result.error().code == ErrorCode::AssetFormatUnsupported);
	FLOWUI_CHECK(fixture.manager.getFontById(1u) == nullptr);
#endif
}

} // namespace
int main() {
	try {
		FlowUi::test::HeadlessVulkanFixture vulkan;
		FlowUi::test::Runner runner;
		runner.run("numeric family selection, frozen lookup and retained runtime spelling",
				   [&] { testNumericFamilySelectionAndOwnership(vulkan); });
		runner.run("captured frame atlas alias survives growth and frozen copy on write",
				   [&] { testCapturedAtlasAliasSurvivesFontPublicationReplacement(vulkan); });
		runner.run("font captures reuse aliases, move leases and bound retained generations",
				   [&] { testCaptureReuseAndGenerationAdmission(vulkan); });
		runner.run(
			"retained atlas append within capacity copies backing and preserves exact pixels",
			[&] { testRetainedAtlasAppendWithinCapacityCopiesBacking(vulkan); });
		runner.run("font upload and map staging failure restore IDs, records and atlas",
				   [&] { testUploadAndMapRollback(vulkan); });
		runner.run("font family rollback preserves existing face and borrowed bytes precedence",
				   [&] { testFamilyRollbackAndBorrowedPrecedence(vulkan); });
		runner.run(
			"failed family after native atlas growth preserves live faces and invalidates borrows",
			[&] { testFamilyFailureAfterAtlasGrowth(vulkan); });
		runner.run("managed glyph export survives unrelated registrations and atlas replacement",
				   [&] { testManagedGlyphExportAndNeutralAtlas(vulkan); });
		runner.run(
			"font manager runtime baking policy reaches the selected provider only when enabled",
			[&] { testRuntimeBakingPolicy(vulkan); });
		return runner.finish();
	} catch (const FlowUi::test::VulkanUnavailable& exception) {
		std::cerr << exception.what() << '\n';
#ifdef FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
		return 1;
#else
		return 77;
#endif
	}
}
