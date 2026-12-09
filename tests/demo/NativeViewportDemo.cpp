#include "FlowUi/Public/Core/application/App.hpp"
#include "FlowUi/Public/Core/errorManagement/Exception.hpp"
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <vector>

namespace {
using namespace FlowUi;
namespace native = FlowUi::vulkan;

constexpr ResourceKey sceneKey{"native-demo/scene"};
constexpr ResourceKey clearKey{"native-demo/clear"};
constexpr ResourceKey albedoKey{"native-demo/albedo"};
constexpr VkFormat colorFormat = VK_FORMAT_R8G8B8A8_UNORM;
constexpr PixelExtent checkExtent{320, 180};
using Pixel = std::array<uint8_t, 4>;
constexpr size_t checkPixelCount = checkExtent.width * checkExtent.height;

struct Vertex {
	std::array<float, 3> position{};
	std::array<float, 2> uv{};
};

constexpr std::array<Vertex, 13> vertices{{
	{{-1, -1, -1}, {0, 0}}, {{1, -1, -1}, {1, 0}},
	{{1, 1, -1}, {1, 1}}, {{-1, 1, -1}, {0, 1}},
	{{-1, -1, 1}, {0, 0}}, {{1, -1, 1}, {1, 0}},
	{{1, 1, 1}, {1, 1}}, {{-1, 1, 1}, {0, 1}},
	{{-1, -1, -1}, {0, 0}}, {{1, -1, -1}, {1, 0}},
	{{1, -1, 1}, {1, 1}}, {{-1, -1, 1}, {0, 1}},
	{{0, 1, 0}, {0.5f, 0.5f}},
}};
constexpr std::array<uint32_t, 54> indices{
	0, 1, 2, 0, 2, 3, 5, 4, 7, 5, 7, 6, 4, 0, 3, 4, 3, 7,
	1, 5, 6, 1, 6, 2, 3, 2, 6, 3, 6, 7, 4, 5, 1, 4, 1, 0,
	0, 1, 2, 0, 2, 3, 0, 4, 1, 1, 4, 2, 2, 4, 3, 3, 4, 0,
};

struct DrawConstants {
	std::array<float, 16> clipFromModel{};
	std::array<float, 4> tint{};
};
static_assert(sizeof(DrawConstants) == 80);
struct DrawItem {
	DrawConstants constants{};
	uint32_t indexCount = 0;
	uint32_t firstIndex = 0;
	int32_t baseVertex = 0;
};
struct PreparedScene {
	std::array<DrawItem, 2> objects{};
	VkPipeline pipeline = VK_NULL_HANDLE;
	VkPipelineLayout layout = VK_NULL_HANDLE;
	VkBuffer vertices = VK_NULL_HANDLE;
	VkBuffer indices = VK_NULL_HANDLE;
	VkDescriptorSet albedo = VK_NULL_HANDLE;
	VkImage depth = VK_NULL_HANDLE;
	VkImageView depthView = VK_NULL_HANDLE;
	VkBuffer readback = VK_NULL_HANDLE;
	bool reversed = false;
	bool depthReused = false;
};

template <typename Value>
[[nodiscard]] Value checked(Result<Value> result) {
	if (!result)
		throw FlowUiException(result.error());
	return std::move(*result);
}
void checked(Status result) {
	if (!result)
		throw FlowUiException(result.error());
}
template <typename Value>
void requireResult(Result<Value> result) {
	if (!result)
		throw FlowUiException(result.error());
}
void checked(VkResult result) {
	if (result == VK_SUCCESS)
		return;
	const auto code = result == VK_ERROR_DEVICE_LOST ? ErrorCode::VulkanDeviceLost
													: ErrorCode::VulkanNativeCallFailed;
	throw FlowUiException(makeError(code, ErrorSite::ViewportPrepare, 0, 0,
									 static_cast<uint32_t>(result)));
}

[[nodiscard]] std::vector<uint32_t> readShader(const std::filesystem::path& path) {
	std::ifstream input(path, std::ios::binary | std::ios::ate);
	const auto size = static_cast<std::streamsize>(input.tellg());
	if (!input || size <= 0 || size % static_cast<std::streamsize>(sizeof(uint32_t)))
		throw std::runtime_error("Invalid SPIR-V asset at " + path.string());
	std::vector<uint32_t> words(static_cast<size_t>(size) / sizeof(uint32_t));
	input.seekg(0);
	if (!input.read(reinterpret_cast<char*>(words.data()), size))
		throw std::runtime_error("Could not read " + path.string());
	return words;
}

struct BufferAllocation {
	VkBuffer buffer = VK_NULL_HANDLE;
	VkDeviceMemory memory = VK_NULL_HANDLE;
};

struct AttemptResources {
	native::NativeUseReceipt use{};
	VkExtent2D extent{};
	VkImage depth = VK_NULL_HANDLE;
	VkImageView depthView = VK_NULL_HANDLE;
	VkDeviceMemory depthMemory = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
	VkDescriptorSet albedo = VK_NULL_HANDLE;
};

[[nodiscard]] DrawConstants transform(VkExtent2D extent, float angle, float x, float depth,
									  std::array<float, 4> tint) noexcept {
	const float sinY = std::sin(angle);
	const float cosY = std::cos(angle);
	constexpr float sinX = 0.40f;
	constexpr float cosX = 0.916515f;
	const float horizontal = 0.45f * std::min(1.0f,
		static_cast<float>(extent.height) / static_cast<float>(extent.width));
	constexpr float vertical = 0.40f;
	constexpr float depthScale = 0.14f;
	return {
		.clipFromModel = {
			horizontal * cosY, vertical * sinX * sinY, -depthScale * cosX * sinY, 0,
			0, vertical * cosX, depthScale * sinX, 0,
			horizontal * sinY, -vertical * sinX * cosY, depthScale * cosX * cosY, 0,
			x, 0, depth, 1},
		.tint = tint,
	};
}

class SceneGpu {
public:
	SceneGpu() = default;
	SceneGpu(const SceneGpu&) = delete;
	SceneGpu& operator=(const SceneGpu&) = delete;
	~SceneGpu() { destroy(); }

	void initialize(App& app, const native::VulkanResources& roots,
					const std::filesystem::path& vertexPath, const std::filesystem::path& fragmentPath) {
		app_ = &app;
		device_ = roots.device;
		physical_ = roots.physicalDevice;
		domain_ = roots.graphicsDomainIdentity;
		epoch_ = roots.deviceEpoch;
		requireResult(native::registerNativeCleanup(app, {this, [](void* owner) noexcept -> Status {
			static_cast<SceneGpu*>(owner)->destroy();
			return {};
		}}));
		depthFormat_ = chooseDepthFormat();
		createBuffer(vertexBuffer_, std::as_bytes(std::span(vertices)), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
		createBuffer(indexBuffer_, std::as_bytes(std::span(indices)), VK_BUFFER_USAGE_INDEX_BUFFER_BIT);
		buildPipeline(readShader(vertexPath), readShader(fragmentPath));
	}

	void beginPixelCheck(bool reversed) {
		if (!readback_.buffer)
			allocateBuffer(readback_, checkPixelCount * sizeof(Pixel),
						   VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT);
		reversed_ = reversed;
	}

	/** Read only after the hidden job supplying this snapshot has completed. */
	[[nodiscard]] std::vector<Pixel> checkedPixels() {
		std::vector<Pixel> pixels(checkPixelCount);
		void* mapped = nullptr;
		checked(vkMapMemory(device_, readback_.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
		const VkMappedMemoryRange read{
			.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = readback_.memory,
			.size = VK_WHOLE_SIZE};
		const auto result = vkInvalidateMappedMemoryRanges(device_, 1, &read);
		if (result == VK_SUCCESS)
			std::memcpy(pixels.data(), mapped, pixels.size() * sizeof(Pixel));
		vkUnmapMemory(device_, readback_.memory);
		checked(result);
		return pixels;
	}

	[[nodiscard]] Result<PreparedScene> prepare(native::PrepareContext& context) noexcept try {
		if (context.roots.graphicsDomainIdentity != domain_ || context.roots.deviceEpoch != epoch_ ||
			context.target.colorFormat != colorFormat || context.target.samples != VK_SAMPLE_COUNT_1_BIT)
			return unexpectedError(makeError(ErrorCode::RendererGenerationStale,
											 ErrorSite::ViewportPrepare));
		const auto albedo = context.sampledImage(albedoKey);
		if (!albedo)
			return unexpectedError(albedo.error());
		auto* resources = freeAttempt();
		if (!resources)
			return unexpectedError(makeError(ErrorCode::FrameNotReady, ErrorSite::ViewportPrepare));
		const auto extent = context.target.extent;
		if (readback_.buffer &&
			(extent.width != checkExtent.width || extent.height != checkExtent.height))
			return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid,
											 ErrorSite::ViewportPrepare));
		const bool reuseDepth =
			resources->depthView && resources->extent.width == extent.width &&
			resources->extent.height == extent.height;
		if (!reuseDepth) {
			destroyAttempt(*resources);
			try {
				buildAttempt(*resources, extent);
			} catch (...) {
				destroyAttempt(*resources);
				throw;
			}
		}

		const VkDescriptorImageInfo image{albedo->sampler, albedo->view, albedo->layout};
		const VkWriteDescriptorSet write{
			.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
			.dstSet = resources->albedo,
			.dstBinding = 0,
			.descriptorCount = 1,
			.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
			.pImageInfo = &image,
		};
		vkUpdateDescriptorSets(device_, 1, &write, 0, nullptr);
		checked(native::retainNativeUse(*app_, context.useReceipt));
		resources->use = context.useReceipt;
		return PreparedScene{
			.objects = {{
				{transform(extent, 0.49f, -0.13f, 0.58f, {0.70f, 2.4f, 3.7f, 1}), 36, 0, 0},
				{transform(extent, -0.46f, 0.18f, 0.39f, {3.8f, 2.0f, 0.65f, 1}), 18, 36, 8},
			}},
			.pipeline = pipeline_,
			.layout = layout_,
			.vertices = vertexBuffer_.buffer,
			.indices = indexBuffer_.buffer,
			.albedo = resources->albedo,
			.depth = resources->depth,
			.depthView = resources->depthView,
			.readback = readback_.buffer,
			.reversed = reversed_,
			.depthReused = reuseDepth,
		};
	} catch (const FlowUiException& error) {
		return unexpectedError(error.error());
	}

private:
	[[nodiscard]] uint32_t memoryType(uint32_t allowed, VkMemoryPropertyFlags required) const {
		VkPhysicalDeviceMemoryProperties properties{};
		vkGetPhysicalDeviceMemoryProperties(physical_, &properties);
		for (uint32_t index = 0; index < properties.memoryTypeCount; ++index)
			if ((allowed & (1u << index)) &&
				(properties.memoryTypes[index].propertyFlags & required) == required)
				return index;
		throw FlowUiException(makeError(ErrorCode::VulkanDeviceUnavailable, ErrorSite::ViewportPrepare));
	}

	[[nodiscard]] VkFormat chooseDepthFormat() const {
		for (const VkFormat format : {VK_FORMAT_D32_SFLOAT, VK_FORMAT_D16_UNORM}) {
			VkFormatProperties properties{};
			vkGetPhysicalDeviceFormatProperties(physical_, format, &properties);
			if (properties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
				return format;
		}
		throw FlowUiException(makeError(ErrorCode::VulkanFeatureMissing, ErrorSite::ViewportPrepare));
	}

	void allocateBuffer(BufferAllocation& owner, VkDeviceSize size, VkBufferUsageFlags usage) {
		const VkBufferCreateInfo bufferInfo{
			.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage,
			.sharingMode = VK_SHARING_MODE_EXCLUSIVE};
		checked(vkCreateBuffer(device_, &bufferInfo, nullptr, &owner.buffer));
		VkMemoryRequirements requirements{};
		vkGetBufferMemoryRequirements(device_, owner.buffer, &requirements);
		const VkMemoryAllocateInfo allocation{
			.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = requirements.size,
			.memoryTypeIndex = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT)};
		checked(vkAllocateMemory(device_, &allocation, nullptr, &owner.memory));
		checked(vkBindBufferMemory(device_, owner.buffer, owner.memory, 0));
	}

	void createBuffer(BufferAllocation& owner, std::span<const std::byte> bytes, VkBufferUsageFlags usage) {
		allocateBuffer(owner, bytes.size(), usage);
		void* mapped = nullptr;
		checked(vkMapMemory(device_, owner.memory, 0, VK_WHOLE_SIZE, 0, &mapped));
		std::memcpy(mapped, bytes.data(), bytes.size());
		const VkMappedMemoryRange written{
			.sType = VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE, .memory = owner.memory, .size = VK_WHOLE_SIZE};
		const auto flushed = vkFlushMappedMemoryRanges(device_, 1, &written);
		vkUnmapMemory(device_, owner.memory);
		checked(flushed);
	}

	void buildPipeline(std::span<const uint32_t> vertexWords, std::span<const uint32_t> fragmentWords);
	void buildAttempt(AttemptResources& resources, VkExtent2D extent);

	[[nodiscard]] AttemptResources* freeAttempt() {
		for (auto& resources : attempts_) {
			if (!resources.use)
				return &resources;
			if (checked(native::pollNativeUse(*app_, resources.use)).retired()) {
				checked(native::releaseNativeUse(*app_, resources.use));
				resources.use = {};
				return &resources;
			}
		}
		return nullptr;
	}

	void destroyAttempt(AttemptResources& resources) noexcept {
		if (resources.descriptorPool)
			vkDestroyDescriptorPool(device_, resources.descriptorPool, nullptr);
		if (resources.depthView)
			vkDestroyImageView(device_, resources.depthView, nullptr);
		if (resources.depth)
			vkDestroyImage(device_, resources.depth, nullptr);
		if (resources.depthMemory)
			vkFreeMemory(device_, resources.depthMemory, nullptr);
		resources = {};
	}
	void destroy() noexcept {
		if (!device_)
			return;
		for (auto& resources : attempts_)
			destroyAttempt(resources);
		if (pipeline_)
			vkDestroyPipeline(device_, pipeline_, nullptr);
		if (layout_)
			vkDestroyPipelineLayout(device_, layout_, nullptr);
		if (descriptorLayout_)
			vkDestroyDescriptorSetLayout(device_, descriptorLayout_, nullptr);
		for (const auto& buffer : {vertexBuffer_, indexBuffer_, readback_}) {
			if (buffer.buffer)
				vkDestroyBuffer(device_, buffer.buffer, nullptr);
			if (buffer.memory)
				vkFreeMemory(device_, buffer.memory, nullptr);
		}
		device_ = VK_NULL_HANDLE;
	}

	std::array<AttemptResources, maximumRendererFramesInFlight * 2u> attempts_{};
	BufferAllocation vertexBuffer_{}, indexBuffer_{}, readback_{};
	App* app_ = nullptr;
	VkDevice device_ = VK_NULL_HANDLE;
	VkPhysicalDevice physical_ = VK_NULL_HANDLE;
	VkPipeline pipeline_ = VK_NULL_HANDLE;
	VkPipelineLayout layout_ = VK_NULL_HANDLE;
	VkDescriptorSetLayout descriptorLayout_ = VK_NULL_HANDLE;
	uint64_t domain_ = 0, epoch_ = 0;
	VkFormat depthFormat_ = VK_FORMAT_UNDEFINED;
	bool reversed_ = false;
};

struct ShaderModule {
	VkDevice device = VK_NULL_HANDLE;
	VkShaderModule module = VK_NULL_HANDLE;

	ShaderModule(VkDevice owningDevice, std::span<const uint32_t> words) : device(owningDevice) {
		const VkShaderModuleCreateInfo info{
			.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
			.codeSize = words.size_bytes(), .pCode = words.data()};
		checked(vkCreateShaderModule(device, &info, nullptr, &module));
	}
	ShaderModule(const ShaderModule&) = delete;
	ShaderModule& operator=(const ShaderModule&) = delete;
	~ShaderModule() { vkDestroyShaderModule(device, module, nullptr); }
};

void SceneGpu::buildPipeline(std::span<const uint32_t> vertexWords,
							 std::span<const uint32_t> fragmentWords) {
	const VkDescriptorSetLayoutBinding texture{
		.binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
		.descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
	const VkDescriptorSetLayoutCreateInfo descriptorInfo{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
		.bindingCount = 1, .pBindings = &texture};
	checked(vkCreateDescriptorSetLayout(device_, &descriptorInfo, nullptr, &descriptorLayout_));
	const VkPushConstantRange constants{
		.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
		.size = sizeof(DrawConstants)};
	const VkPipelineLayoutCreateInfo layoutInfo{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
		.setLayoutCount = 1, .pSetLayouts = &descriptorLayout_,
		.pushConstantRangeCount = 1, .pPushConstantRanges = &constants};
	checked(vkCreatePipelineLayout(device_, &layoutInfo, nullptr, &layout_));

	const ShaderModule vertex{device_, vertexWords};
	const ShaderModule fragment{device_, fragmentWords};
	const std::array<VkPipelineShaderStageCreateInfo, 2> stages{{
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		 .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vertex.module, .pName = "main"},
		{.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
		 .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fragment.module, .pName = "main"},
	}};
	const VkVertexInputBindingDescription vertexBinding{0, sizeof(Vertex), VK_VERTEX_INPUT_RATE_VERTEX};
	const std::array<VkVertexInputAttributeDescription, 2> attributes{{
		{0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(Vertex, position)},
		{1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(Vertex, uv)},
	}};
	const VkPipelineVertexInputStateCreateInfo vertexInput{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
		.vertexBindingDescriptionCount = 1, .pVertexBindingDescriptions = &vertexBinding,
		.vertexAttributeDescriptionCount = attributes.size(),
		.pVertexAttributeDescriptions = attributes.data()};
	const VkPipelineInputAssemblyStateCreateInfo assembly{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
		.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
	const VkPipelineViewportStateCreateInfo viewport{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
		.viewportCount = 1, .scissorCount = 1};
	const VkPipelineRasterizationStateCreateInfo rasterization{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
		.polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE,
		.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE, .lineWidth = 1.0f};
	const VkPipelineMultisampleStateCreateInfo multisample{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
		.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
	const VkPipelineDepthStencilStateCreateInfo depth{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
		.depthTestEnable = VK_TRUE, .depthWriteEnable = VK_TRUE, .depthCompareOp = VK_COMPARE_OP_LESS};
	const VkPipelineColorBlendAttachmentState blendAttachment{
		.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
						  VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT};
	const VkPipelineColorBlendStateCreateInfo blend{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
		.attachmentCount = 1, .pAttachments = &blendAttachment};
	const std::array dynamicStates{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
	const VkPipelineDynamicStateCreateInfo dynamic{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
		.dynamicStateCount = dynamicStates.size(), .pDynamicStates = dynamicStates.data()};
	const VkPipelineRenderingCreateInfo rendering{
		.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
		.colorAttachmentCount = 1, .pColorAttachmentFormats = &colorFormat,
		.depthAttachmentFormat = depthFormat_};
	const VkGraphicsPipelineCreateInfo pipelineInfo{
		.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &rendering,
		.stageCount = stages.size(), .pStages = stages.data(), .pVertexInputState = &vertexInput,
		.pInputAssemblyState = &assembly, .pViewportState = &viewport,
		.pRasterizationState = &rasterization, .pMultisampleState = &multisample,
		.pDepthStencilState = &depth, .pColorBlendState = &blend, .pDynamicState = &dynamic,
		.layout = layout_};
	checked(vkCreateGraphicsPipelines(device_, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline_));
}

void SceneGpu::buildAttempt(AttemptResources& resources, VkExtent2D extent) {
	resources.extent = extent;
	const VkImageCreateInfo image{
		.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D,
		.format = depthFormat_, .extent = {extent.width, extent.height, 1},
		.mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
		.tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT,
		.sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
	checked(vkCreateImage(device_, &image, nullptr, &resources.depth));
	VkMemoryRequirements requirements{};
	vkGetImageMemoryRequirements(device_, resources.depth, &requirements);
	const VkMemoryAllocateInfo allocation{
		.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = requirements.size,
		.memoryTypeIndex = memoryType(requirements.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)};
	checked(vkAllocateMemory(device_, &allocation, nullptr, &resources.depthMemory));
	checked(vkBindImageMemory(device_, resources.depth, resources.depthMemory, 0));
	const VkImageViewCreateInfo imageView{
		.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = resources.depth,
		.viewType = VK_IMAGE_VIEW_TYPE_2D, .format = depthFormat_,
		.subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
	checked(vkCreateImageView(device_, &imageView, nullptr, &resources.depthView));

	const VkDescriptorPoolSize texture{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1};
	const VkDescriptorPoolCreateInfo pool{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = 1,
		.poolSizeCount = 1, .pPoolSizes = &texture};
	checked(vkCreateDescriptorPool(device_, &pool, nullptr, &resources.descriptorPool));
	const VkDescriptorSetAllocateInfo set{
		.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
		.descriptorPool = resources.descriptorPool, .descriptorSetCount = 1,
		.pSetLayouts = &descriptorLayout_};
	checked(vkAllocateDescriptorSets(device_, &set, &resources.albedo));
}

[[nodiscard]] native::OutputBoundary recordPixelCheck(const native::RawViewportContext& context,
													  VkBuffer readback) noexcept {
	const auto commands = context.commandBuffer;
	VkImageMemoryBarrier image{
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
		.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
		.oldLayout = context.initialLayout, .newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = context.outputImage, .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
	vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
						 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &image);
	const VkBufferImageCopy copy{
		.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1},
		.imageExtent = {checkExtent.width, checkExtent.height, 1}};
	vkCmdCopyImageToBuffer(commands, context.outputImage, image.newLayout, readback, 1, &copy);

	image.oldLayout = image.newLayout;
	image.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
	image.srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
	image.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
	VkBufferMemoryBarrier buffer{
		.sType = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
		.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.buffer = readback, .size = VK_WHOLE_SIZE};
	vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
						 0, 0, nullptr, 1, &buffer, 1, &image);
	// Restore the identical bytes through the provider's writable transfer return boundary.
	vkCmdCopyBufferToImage(commands, readback, context.outputImage, image.newLayout, 1, &copy);
	buffer.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
	vkCmdPipelineBarrier(commands, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
						 0, 0, nullptr, 1, &buffer, 0, nullptr);
	return {.finalLayout = image.newLayout, .finalStages = VK_PIPELINE_STAGE_TRANSFER_BIT,
			.finalAccess = VK_ACCESS_TRANSFER_WRITE_BIT};
}

[[nodiscard]] Result<native::OutputBoundary>
recordScene(const native::RawViewportContext& context, const PreparedScene& scene) noexcept {
	const auto commands = context.commandBuffer;
	const auto extent = context.target.extent;
	constexpr VkPipelineStageFlags depthStages =
		VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT | VK_PIPELINE_STAGE_LATE_FRAGMENT_TESTS_BIT;
	const VkImageMemoryBarrier depthTransition{
		.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
		.srcAccessMask = scene.depthReused ? VkAccessFlags{VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT} : 0u,
		.dstAccessMask = VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
						 VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
		.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
		.newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
		.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
		.image = scene.depth, .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, 0, 1}};
	vkCmdPipelineBarrier(commands,
		scene.depthReused ? depthStages : VkPipelineStageFlags{VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT},
		depthStages, 0, 0, nullptr, 0, nullptr, 1, &depthTransition);
	const VkRenderingAttachmentInfo color{
		.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
		.imageView = context.outputView, .imageLayout = context.initialLayout,
		.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR, .storeOp = VK_ATTACHMENT_STORE_OP_STORE,
		.clearValue = {.color = {{0.018f, 0.026f, 0.046f, 1.0f}}}};
	const VkRenderingAttachmentInfo depth{
		.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = scene.depthView,
		.imageLayout = depthTransition.newLayout, .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
		.storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE, .clearValue = {.depthStencil = {1, 0}}};
	const VkRenderingInfo rendering{
		.sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = {.extent = extent},
		.layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &color, .pDepthAttachment = &depth};
	vkCmdBeginRendering(commands, &rendering);
	const auto height = static_cast<float>(extent.height);
	const VkViewport viewport{
		.y = height, .width = static_cast<float>(extent.width), .height = -height, .maxDepth = 1};
	const VkRect2D scissor{.extent = extent};
	vkCmdSetViewport(commands, 0, 1, &viewport);
	vkCmdSetScissor(commands, 0, 1, &scissor);
	vkCmdBindPipeline(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, scene.pipeline);
	const VkDeviceSize initialOffset = 0;
	vkCmdBindVertexBuffers(commands, 0, 1, &scene.vertices, &initialOffset);
	vkCmdBindIndexBuffer(commands, scene.indices, initialOffset, VK_INDEX_TYPE_UINT32);
	vkCmdBindDescriptorSets(commands, VK_PIPELINE_BIND_POINT_GRAPHICS, scene.layout,
							0, 1, &scene.albedo, 0, nullptr);
	const auto order = scene.reversed ? std::array{1u, 0u} : std::array{0u, 1u};
	for (const auto objectIndex : order) {
		const auto& object = scene.objects[objectIndex];
		vkCmdPushConstants(commands, scene.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
						   0, sizeof(object.constants), &object.constants);
		vkCmdDrawIndexed(commands, object.indexCount, 1, object.firstIndex, object.baseVertex, 0);
	}
	vkCmdEndRendering(commands);
	if (scene.readback)
		return recordPixelCheck(context, scene.readback);
	return native::OutputBoundary{.finalLayout = context.initialLayout};
}

[[nodiscard]] Status recordClear(const native::InPassContext& context) noexcept {
	VkClearAttachment attachment{};
	attachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
	attachment.clearValue.color = {{0.10f, 0.65f, 0.48f, 1.0f}};
	const VkClearRect rectangle{.rect = {.extent = context.target.extent}, .layerCount = 1};
	vkCmdClearAttachments(context.commandBuffer, 1, &attachment, 1, &rectangle);
	return {};
}

void drawPanel(UiManager& ui, const ViewPortManager& viewports) {
	Clay_ElementDeclaration row{};
	row.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0)};
	row.layout.layoutDirection = CLAY_LEFT_TO_RIGHT;
	row.layout.childGap = 12;
	CLAY(ui.toClaySID("native-demo"), row) {
		Clay_ElementDeclaration scene{};
		scene.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0)};
		scene.image.imageData = ui.imageData(checked(viewports.getTexture(sceneKey)));
		CLAY(ui.toClaySID("native-scene"), scene) {}
		Clay_ElementDeclaration swatch{};
		swatch.layout.sizing = {.width = CLAY_SIZING_FIXED(64), .height = CLAY_SIZING_FIXED(64)};
		swatch.image.imageData = ui.imageData(checked(viewports.getTexture(clearKey)));
		CLAY(ui.toClaySID("native-clear"), swatch) {}
	}
}

void checkHiddenJob(App& app, ViewPortManager& viewports,
					std::chrono::steady_clock::time_point deadline) {
	const auto* viewport = checked(viewports.getViewPort(sceneKey));
	if (!viewport)
		throw std::runtime_error("The native scene registration disappeared");
	const auto ticket = checked(viewports.requestProduction(viewport->imageSource(), checkExtent));
	for (; std::chrono::steady_clock::now() < deadline; std::this_thread::yield()) {
		checked(app.pollEvents());
		const auto observed = checked(viewports.pollProduction(ticket));
		if (observed.state == ViewportProductionState::Completed) {
			if (observed.extent != checkExtent || observed.submissionSerial == 0)
				throw std::runtime_error("The native scene completed without the requested output");
			checked(viewports.releaseProduction(ticket));
			return;
		}
		if (observed.state == ViewportProductionState::Failed ||
			observed.state == ViewportProductionState::Canceled)
			throw FlowUiException(observed.error);
	}
	throw std::runtime_error("The native scene's hidden job did not complete");
}

void checkScenePixels(App& app, ViewPortManager& viewports, SceneGpu& scene) {
	const auto capture = [&](bool reversed) {
		scene.beginPixelCheck(reversed);
		checkHiddenJob(app, viewports, std::chrono::steady_clock::now() + std::chrono::seconds(10));
		return scene.checkedPixels();
	};
	const auto forward = capture(false);
	const auto reverse = capture(true);
	const auto isCube = [](const Pixel& pixel) noexcept {
		return pixel[2] > pixel[0] + 20 && pixel[1] > pixel[0] + 10 && pixel[3] == 255;
	};
	const auto isPyramid = [](const Pixel& pixel) noexcept {
		return pixel[0] > pixel[2] + 25 && pixel[1] > pixel[2] + 10 && pixel[3] == 255;
	};
	const auto isBackground = [](const Pixel& pixel) noexcept {
		return pixel[0] <= 6 && pixel[1] <= 8 && pixel[2] <= 13 && pixel[3] == 255;
	};
	if (!isBackground(forward.front()) || !isBackground(forward.back()) ||
		std::ranges::count_if(forward, isCube) < 500 ||
		std::ranges::count_if(forward, isPyramid) < 500)
		throw std::runtime_error("Expected background, blue cube, and warm pyramid in the readback");
	// This patch lies inside both projected objects, with the pyramid in front.
	for (uint32_t row = 118; row <= 122; ++row) {
		for (uint32_t column = 162; column <= 166; ++column) {
			const auto pixelIndex = row * checkExtent.width + column;
			if (!isPyramid(forward[pixelIndex]) || forward[pixelIndex] != reverse[pixelIndex])
				throw std::runtime_error("Reversing the mesh draws changed the depth-tested overlap");
		}
	}
}
} // namespace

int main(int argumentCount, char** arguments) try {
	bool smoke = false;
	std::filesystem::path vertexPath;
	std::filesystem::path fragmentPath;
	std::filesystem::path albedoPath;
#ifdef FLOWUI_NATIVE_VIEWPORT_DEMO_VERTEX_SPIRV
	vertexPath = FLOWUI_NATIVE_VIEWPORT_DEMO_VERTEX_SPIRV;
#endif
#ifdef FLOWUI_NATIVE_VIEWPORT_DEMO_FRAGMENT_SPIRV
	fragmentPath = FLOWUI_NATIVE_VIEWPORT_DEMO_FRAGMENT_SPIRV;
#endif
#ifdef FLOWUI_NATIVE_VIEWPORT_DEMO_ALBEDO
	albedoPath = FLOWUI_NATIVE_VIEWPORT_DEMO_ALBEDO;
#endif
	for (int argument = 1; argument < argumentCount; ++argument) {
		const std::string_view option = arguments[argument];
		if (option == "--smoke") {
			smoke = true;
		} else if (option == "--shaders" && argument + 2 < argumentCount) {
			vertexPath = arguments[++argument];
			fragmentPath = arguments[++argument];
		} else if (option == "--albedo" && argument + 1 < argumentCount) {
			albedoPath = arguments[++argument];
		} else {
			throw std::runtime_error("Usage: flowui_native_viewport_demo [--smoke] "
									 "[--shaders vertex.spv fragment.spv] [--albedo image]");
		}
	}
	// The application-owned scene must outlive the App's registered native cleanup action.
	SceneGpu scene;
	AppConfig configuration{};
	configuration.window.title = "Vulkan native viewports";
	auto constructed = makeApplication(configuration);
	if (!constructed && smoke &&
		(constructed.error().code == ErrorCode::PlatformInitializationFailed ||
		 constructed.error().code == ErrorCode::VulkanDeviceUnavailable)) {
		std::cerr << "Vulkan native viewport demo unavailable: "
				  << FlowUiException(constructed.error()).what() << '\n';
		return 77;
	}
	App app = checked(std::move(constructed));
	auto& viewports = checked(app.viewPorts()).get();
	const auto roots = checked(native::getNativeResources(viewports));
	scene.initialize(app, roots.get(), vertexPath, fragmentPath);
	requireResult(checked(app.images()).get().register_image_file(albedoKey, albedoPath));
	requireResult(native::createNativeViewport(viewports, clearKey,
		{.pixelExtent = {64, 64}, .sizingPolicy = ViewportSizingPolicy::FixedPixels}, {}, recordClear));
	native::VulkanNativeViewportSettings sceneSettings{
		.mode = native::VulkanViewportMode::SeparatePass,
		.colorFormat = colorFormat, .outputContents = native::OutputContents::Discard};
	if (smoke)
		sceneSettings.outputUsage |= VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	requireResult(native::createNativeViewport(viewports, sceneKey, {}, sceneSettings,
		[&scene](native::PrepareContext& context) noexcept { return scene.prepare(context); },
		recordScene));
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
	uint32_t frames = 0;
	while (!checked(app.shouldClose()) && (!smoke || frames < 4)) {
		checked(app.pollEvents());
		const auto built = app.runFrame(MainWindowId, [&viewports](UiManager& ui, WindowId) {
			drawPanel(ui, viewports);
		});
		if (!built && built.error().code == ErrorCode::FrameNotReady &&
			(!smoke || std::chrono::steady_clock::now() < deadline))
			continue;
		checked(built);
		++frames;
	}
	if (smoke) {
		if (frames != 4)
			throw std::runtime_error("The window closed before the demo rendered four frames");
		checkScenePixels(app, viewports, scene);
		std::cout << "Rendered four visible frames and verified two hidden scene readbacks\n";
	}
	requireResult(native::detachNativeViewport(viewports, sceneKey));
	checked(native::shutdownApplication(app));
	return 0;
} catch (const std::exception& error) {
	std::cerr << "Vulkan native viewport demo failed: " << error.what() << '\n';
	return 1;
}
