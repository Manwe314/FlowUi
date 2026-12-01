#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/ApiBoundary.hpp"
#include "FlowUi/Private/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Public/Resources.hpp"
#include "FlowUi/Public/defaults/TextureDefaults.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#if FLOW_UI_DEV_MODE
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/VulkanGpuTiming.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#endif

#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
void VulkanUiRenderer::appendDevMemorySamples(FlowUi::devSystems::MemorySampleSink& sink,
											  const PreparedUiFrame* prepared) const noexcept {
	try {
		FlowUi::devSystems::DevContainerMemoryAccumulator memory{};
		memory.add(descriptors_.globalsSets);
		memory.add(descriptors_.texturesSets);
		memory.add(frameResources_);
		if (prepared) {
			memory.liveBytes += static_cast<uint64_t>(prepared->instanceCount) * sizeof(UiInstance);
			memory.liveBytes += static_cast<uint64_t>(prepared->runs.size()) * sizeof(UiRun);
			memory.capacityBytes += static_cast<uint64_t>(prepared->runs.size()) * sizeof(UiRun);
			memory.liveBytes +=
				static_cast<uint64_t>(prepared->bindings.size()) * sizeof(PreparedUiBinding);
			memory.capacityBytes +=
				static_cast<uint64_t>(prepared->bindings.size()) * sizeof(PreparedUiBinding);
			memory.objectCount +=
				prepared->instanceCount + prepared->runs.size() + prepared->bindings.size();
			memory.capacityCount += prepared->runs.size() + prepared->bindings.size();
		}
		FlowUi::devSystems::appendManagerSample(
			sink, FlowUi::devSystems::memory_sources::kRenderer.id, memory, windowId_);
		if (prepared) {
			FlowUi::devSystems::MemoryValueSample framePayload{
				.source = FlowUi::devSystems::memory_sources::kRendererFramePayload.id,
				.window = windowId_,
				.logicalLiveBytes =
					static_cast<uint64_t>(prepared->instanceCount) * sizeof(UiInstance),
				.objectCount = prepared->instanceCount,
			};
			framePayload.value_fields =
				uint16_t(FlowUi::devSystems::MemoryValueField::LogicalLive) |
				uint16_t(FlowUi::devSystems::MemoryValueField::Objects);
			(void)sink.append(framePayload);
		}
	} catch (...) {}
}
#endif

namespace {

struct UiQuadVertex {
	float x = 0.0f;
	float y = 0.0f;
	float u = 0.0f;
	float v = 0.0f;
};

using FlowUi::detail::UiPushConstants;

constexpr uint32_t kDefaultMaxUiImageDescriptors = 256;

constexpr const char* kUiSolidVertexShaderFile = "flowui_ui_solid.vert.spv";
constexpr const char* kUiMsdfVertexShaderFile = "flowui_ui_msdf.vert.spv";
constexpr const char* kUiTexturedVertexShaderFile = "flowui_ui_textured.vert.spv";
constexpr const char* kUiSolidFragmentShaderFile = "flowui_ui_solid.frag.spv";
constexpr const char* kUiMsdfFragmentShaderFile = "flowui_ui_msdf.frag.spv";
constexpr const char* kUiTexturedFragmentShaderFile = "flowui_ui_textured.frag.spv";

namespace storage = FlowUi::detail::storage;

template <typename NativeHandle>
static NativeHandle NativeHandleFromBits(NativeHandle value) noexcept {
	return value;
}

template <typename NativeHandle>
static NativeHandle NativeHandleBits(NativeHandle value) noexcept {
	return value;
}

constexpr FlowUi::detail::renderer::VulkanLayoutKey kUiRendererLayoutKey{
	.textureDescriptorCapacity = kDefaultMaxUiImageDescriptors,
	.shaderInterfaceRevision = 2u,
	.pushConstantBytes = sizeof(UiPushConstants),
	.descriptorFeatureFlags = 0x3u,
};
constexpr uint32_t kUiPipelineStateRevision = 3u;
constexpr uint64_t kUiShaderSetFingerprint = 0x464c4f5755490004ull;

static void vkCheck(VkResult result, FlowUi::ErrorSite site, const VulkanContext& context) {
	context.observeNativeResult(result);
	if (result != VK_SUCCESS) {
		FlowUi::ErrorCode code = result == VK_ERROR_DEVICE_LOST
									 ? FlowUi::ErrorCode::VulkanDeviceLost
									 : FlowUi::ErrorCode::VulkanNativeCallFailed;
		if (result == VK_ERROR_OUT_OF_HOST_MEMORY || result == VK_ERROR_OUT_OF_DEVICE_MEMORY) {
			code = FlowUi::ErrorCode::AllocationFailed;
		}
		throw FlowUi::FlowUiException(
			FlowUi::makeError(code, site, 0u, 0u, static_cast<std::uint32_t>(result)));
	}
}

static std::vector<char> readFile(const std::filesystem::path& path) {
	std::ifstream file(path, std::ios::ate | std::ios::binary);
	if (!file) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ShaderUnavailable,
														FlowUi::ErrorSite::RendererLoadShader));
	}

	const std::streamsize size = file.tellg();
	if (size <= 0) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ShaderInvalid,
														FlowUi::ErrorSite::RendererLoadShader));
	}

	std::vector<char> buffer(static_cast<size_t>(size));
	file.seekg(0, std::ios::beg);
	file.read(buffer.data(), size);
	if (!file) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ShaderInvalid,
														FlowUi::ErrorSite::RendererLoadShader));
	}
	if ((buffer.size() % 4) != 0) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ShaderInvalid,
														FlowUi::ErrorSite::RendererLoadShader));
	}
	return buffer;
}

static std::vector<char> readShaderFile(const char* fileName,
										const FlowUi::ResourceConfig& resources) {
	const auto path =
		FlowUi::locate_resource(std::filesystem::path("shaders") / fileName, resources);
	if (!path)
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ShaderUnavailable,
														FlowUi::ErrorSite::RendererLoadShader));
	return readFile(*path);
}

/** Temporary native module ownership ends after pipeline compilation, including partial failure. */
class ShaderModuleOwner final {
public:
	ShaderModuleOwner(VkDevice device, VkShaderModule shaderModule) noexcept
		: device_(device), shaderModule_(shaderModule) {}
	~ShaderModuleOwner() noexcept {
		if (shaderModule_ != VK_NULL_HANDLE)
			vkDestroyShaderModule(device_, shaderModule_, nullptr);
	}
	ShaderModuleOwner(const ShaderModuleOwner&) = delete;
	ShaderModuleOwner& operator=(const ShaderModuleOwner&) = delete;
	[[nodiscard]] VkShaderModule nativeHandle() const noexcept { return shaderModule_; }

private:
	VkDevice device_ = VK_NULL_HANDLE;
	VkShaderModule shaderModule_ = VK_NULL_HANDLE;
};

[[nodiscard]] static ShaderModuleOwner createShaderModule(VulkanContext& context,
														  const std::vector<char>& code) {
	VkShaderModuleCreateInfo createInfo{};
	createInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
	createInfo.codeSize = code.size();
	createInfo.pCode = reinterpret_cast<const uint32_t*>(code.data());
	VkShaderModule shaderModule = VK_NULL_HANDLE;
	vkCheck(vkCreateShaderModule(context.device, &createInfo, nullptr, &shaderModule),
			FlowUi::ErrorSite::RendererLoadShader, context);
	return ShaderModuleOwner{context.device, shaderModule};
}

static size_t CheckedSizeAdd(size_t current, size_t additional) {
	if (additional > std::numeric_limits<size_t>::max() - current) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::ArithmeticOverflow, FlowUi::ErrorSite::RendererConvertCommands));
	}
	return current + additional;
}

static VkRect2D ToVkRect2D(const RectF& rectangle, int framebufferWidth, int framebufferHeight) {
	// Clamp in floating point before narrowing; packet validation already rejects nonfinite values.
	const auto edge = [](double value, int limit) -> int32_t {
		return static_cast<int32_t>(std::clamp(value, 0.0, static_cast<double>(limit)));
	};
	const int32_t left = edge(std::floor(static_cast<double>(rectangle.x)), framebufferWidth);
	const int32_t top = edge(std::floor(static_cast<double>(rectangle.y)), framebufferHeight);
	const int32_t right =
		edge(std::ceil(static_cast<double>(rectangle.x + rectangle.w)), framebufferWidth);
	const int32_t bottom =
		edge(std::ceil(static_cast<double>(rectangle.y + rectangle.h)), framebufferHeight);
	return VkRect2D{{left, top},
					{static_cast<uint32_t>(std::max(0, right - left)),
					 static_cast<uint32_t>(std::max(0, bottom - top))}};
}

static VkPipeline createGraphicsPipeline(VulkanContext& context, VkPipelineLayout layout,
										 VkFormat format, const char* vertexFile,
										 const char* fragmentFile, bool requiresUvVertexAttribute,
										 const FlowUi::ResourceConfig& resources) {
	const VkDevice device = context.device;
	if (format == VK_FORMAT_UNDEFINED) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererConfigurationInvalid,
							  FlowUi::ErrorSite::RendererPublishPipeline));
	}

	const std::vector<char> vertexCode = readShaderFile(vertexFile, resources);
	const std::vector<char> fragmentCode = readShaderFile(fragmentFile, resources);
	const auto vertexModule = createShaderModule(context, vertexCode);
	const auto fragmentModule = createShaderModule(context, fragmentCode);

	VkPipelineShaderStageCreateInfo shaderStages[2]{};
	shaderStages[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	shaderStages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
	shaderStages[0].module = vertexModule.nativeHandle();
	shaderStages[0].pName = "main";
	shaderStages[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
	shaderStages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
	shaderStages[1].module = fragmentModule.nativeHandle();
	shaderStages[1].pName = "main";

	VkVertexInputBindingDescription binding{};
	binding.binding = 0;
	binding.stride = sizeof(UiQuadVertex);
	binding.inputRate = VK_VERTEX_INPUT_RATE_VERTEX;

	VkVertexInputAttributeDescription attributes[2]{};
	attributes[0].location = 0;
	attributes[0].binding = 0;
	attributes[0].format = VK_FORMAT_R32G32_SFLOAT;
	attributes[0].offset = static_cast<uint32_t>(offsetof(UiQuadVertex, x));
	attributes[1].location = 1;
	attributes[1].binding = 0;
	attributes[1].format = VK_FORMAT_R32G32_SFLOAT;
	attributes[1].offset = static_cast<uint32_t>(offsetof(UiQuadVertex, u));

	VkPipelineVertexInputStateCreateInfo vertexInput{};
	vertexInput.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
	vertexInput.vertexBindingDescriptionCount = 1;
	vertexInput.pVertexBindingDescriptions = &binding;
	vertexInput.vertexAttributeDescriptionCount = requiresUvVertexAttribute ? 2u : 1u;
	vertexInput.pVertexAttributeDescriptions = attributes;

	VkPipelineInputAssemblyStateCreateInfo inputAssembly{};
	inputAssembly.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
	inputAssembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
	inputAssembly.primitiveRestartEnable = VK_FALSE;

	VkPipelineViewportStateCreateInfo viewportState{};
	viewportState.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
	viewportState.viewportCount = 1;
	viewportState.scissorCount = 1;

	VkPipelineRasterizationStateCreateInfo rasterization{};
	rasterization.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
	rasterization.depthClampEnable = VK_FALSE;
	rasterization.rasterizerDiscardEnable = VK_FALSE;
	rasterization.polygonMode = VK_POLYGON_MODE_FILL;
	rasterization.cullMode = VK_CULL_MODE_NONE;
	rasterization.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE;
	rasterization.depthBiasEnable = VK_FALSE;
	rasterization.lineWidth = 1.0f;

	VkPipelineMultisampleStateCreateInfo multisample{};
	multisample.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
	multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
	multisample.sampleShadingEnable = VK_FALSE;

	VkPipelineColorBlendAttachmentState blendAttachment{};
	blendAttachment.blendEnable = VK_TRUE;
	blendAttachment.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
	blendAttachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	blendAttachment.colorBlendOp = VK_BLEND_OP_ADD;
	blendAttachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
	blendAttachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
	blendAttachment.alphaBlendOp = VK_BLEND_OP_ADD;
	blendAttachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
									 VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;

	VkPipelineColorBlendStateCreateInfo blendState{};
	blendState.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
	blendState.logicOpEnable = VK_FALSE;
	blendState.attachmentCount = 1;
	blendState.pAttachments = &blendAttachment;

	const VkDynamicState dynamicStates[] = {
		VK_DYNAMIC_STATE_VIEWPORT,
		VK_DYNAMIC_STATE_SCISSOR,
	};
	VkPipelineDynamicStateCreateInfo dynamicState{};
	dynamicState.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
	dynamicState.dynamicStateCount = 2;
	dynamicState.pDynamicStates = dynamicStates;

	VkPipelineRenderingCreateInfo rendering{};
	rendering.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
	rendering.colorAttachmentCount = 1;
	rendering.pColorAttachmentFormats = &format;

	VkGraphicsPipelineCreateInfo pipelineInfo{};
	pipelineInfo.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
	pipelineInfo.pNext = &rendering;
	pipelineInfo.stageCount = 2;
	pipelineInfo.pStages = shaderStages;
	pipelineInfo.pVertexInputState = &vertexInput;
	pipelineInfo.pInputAssemblyState = &inputAssembly;
	pipelineInfo.pViewportState = &viewportState;
	pipelineInfo.pRasterizationState = &rasterization;
	pipelineInfo.pMultisampleState = &multisample;
	pipelineInfo.pDepthStencilState = nullptr;
	pipelineInfo.pColorBlendState = &blendState;
	pipelineInfo.pDynamicState = &dynamicState;
	pipelineInfo.layout = layout;
	pipelineInfo.renderPass = VK_NULL_HANDLE;
	pipelineInfo.subpass = 0;

	VkPipeline pipeline = VK_NULL_HANDLE;
	const VkResult result =
		vkCreateGraphicsPipelines(device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipeline);

	if (result != VK_SUCCESS && pipeline != VK_NULL_HANDLE)
		vkDestroyPipeline(device, pipeline, nullptr);
	vkCheck(result, FlowUi::ErrorSite::RendererPublishPipeline, context);
	return pipeline;
}

static void DestroyPipelines(VkDevice device, VulkanUiRenderer::Pipelines& pipelines_) {
	if (pipelines_.solid != VK_NULL_HANDLE) {
		vkDestroyPipeline(device, pipelines_.solid, nullptr);
		pipelines_.solid = VK_NULL_HANDLE;
	}
	if (pipelines_.msdf != VK_NULL_HANDLE) {
		vkDestroyPipeline(device, pipelines_.msdf, nullptr);
		pipelines_.msdf = VK_NULL_HANDLE;
	}
	if (pipelines_.textured != VK_NULL_HANDLE) {
		vkDestroyPipeline(device, pipelines_.textured, nullptr);
		pipelines_.textured = VK_NULL_HANDLE;
	}
}

static void CreatePipelines(VulkanContext& context, VulkanUiRenderer::Pipelines& pipelines_,
							VkFormat format, const FlowUi::ResourceConfig& resources) {
	pipelines_.solid =
		createGraphicsPipeline(context, pipelines_.layout, format, kUiSolidVertexShaderFile,
							   kUiSolidFragmentShaderFile, false, resources);
	pipelines_.msdf =
		createGraphicsPipeline(context, pipelines_.layout, format, kUiMsdfVertexShaderFile,
							   kUiMsdfFragmentShaderFile, true, resources);
	pipelines_.textured =
		createGraphicsPipeline(context, pipelines_.layout, format, kUiTexturedVertexShaderFile,
							   kUiTexturedFragmentShaderFile, true, resources);
}

static void DestroyPipelineObjects(VkDevice device, VulkanUiRenderer::Pipelines& pipelines_) {
	DestroyPipelines(device, pipelines_);
	if (pipelines_.layout != VK_NULL_HANDLE) {
		vkDestroyPipelineLayout(device, pipelines_.layout, nullptr);
		pipelines_.layout = VK_NULL_HANDLE;
	}
}

static void DestroyDescriptorObjects(VkDevice device, VulkanUiRenderer::Descriptors& descriptors_) {
	if (descriptors_.pool != VK_NULL_HANDLE) {
		vkDestroyDescriptorPool(device, descriptors_.pool, nullptr);
		descriptors_.pool = VK_NULL_HANDLE;
	}
	descriptors_.globalsSets.clear();
	descriptors_.texturesSets.clear();

	if (descriptors_.set0 != VK_NULL_HANDLE) {
		vkDestroyDescriptorSetLayout(device, descriptors_.set0, nullptr);
		descriptors_.set0 = VK_NULL_HANDLE;
	}
	if (descriptors_.set1 != VK_NULL_HANDLE) {
		vkDestroyDescriptorSetLayout(device, descriptors_.set1, nullptr);
		descriptors_.set1 = VK_NULL_HANDLE;
	}
}

static void CreateLayoutObjects(VulkanContext& context, VulkanUiRenderer& renderer) {
	const VkDevice device = context.device;
	if (renderer.maxUiImageDescriptors_ == 0u) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererConfigurationInvalid,
							  FlowUi::ErrorSite::RendererPublishLayout));
	}
	VkDescriptorSetLayoutBinding globalsBinding{};
	globalsBinding.binding = 0;
	globalsBinding.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	globalsBinding.descriptorCount = 1;
	globalsBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;

	VkDescriptorSetLayoutCreateInfo set0Info{};
	set0Info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	set0Info.bindingCount = 1;
	set0Info.pBindings = &globalsBinding;
	vkCheck(vkCreateDescriptorSetLayout(device, &set0Info, nullptr, &renderer.descriptors_.set0),
			FlowUi::ErrorSite::RendererPublishLayout, context);

	std::array<VkDescriptorSetLayoutBinding, 2> textureBindings{};
	textureBindings[0].binding = 0;
	textureBindings[0].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	textureBindings[0].descriptorCount = 1;
	textureBindings[0].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

	textureBindings[1].binding = 1;
	textureBindings[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	textureBindings[1].descriptorCount = renderer.maxUiImageDescriptors_;
	textureBindings[1].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

	const std::array<VkDescriptorBindingFlags, 2> bindingFlags = {
		0u,
		VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT,
	};
	VkDescriptorSetLayoutBindingFlagsCreateInfo bindingFlagsInfo{};
	bindingFlagsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO;
	bindingFlagsInfo.bindingCount = static_cast<uint32_t>(bindingFlags.size());
	bindingFlagsInfo.pBindingFlags = bindingFlags.data();

	VkDescriptorSetLayoutCreateInfo set1Info{};
	set1Info.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
	set1Info.pNext = &bindingFlagsInfo;
	set1Info.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
	set1Info.bindingCount = static_cast<uint32_t>(textureBindings.size());
	set1Info.pBindings = textureBindings.data();
	vkCheck(vkCreateDescriptorSetLayout(device, &set1Info, nullptr, &renderer.descriptors_.set1),
			FlowUi::ErrorSite::RendererPublishLayout, context);

	const std::array<VkDescriptorSetLayout, 2> setLayouts = {
		renderer.descriptors_.set0,
		renderer.descriptors_.set1,
	};
	VkPushConstantRange pushRange{};
	pushRange.stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
	pushRange.offset = 0;
	pushRange.size = sizeof(UiPushConstants);
	VkPipelineLayoutCreateInfo pipelineLayoutInfo{};
	pipelineLayoutInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
	pipelineLayoutInfo.setLayoutCount = static_cast<uint32_t>(setLayouts.size());
	pipelineLayoutInfo.pSetLayouts = setLayouts.data();
	pipelineLayoutInfo.pushConstantRangeCount = 1;
	pipelineLayoutInfo.pPushConstantRanges = &pushRange;
	vkCheck(
		vkCreatePipelineLayout(device, &pipelineLayoutInfo, nullptr, &renderer.pipelines_.layout),
		FlowUi::ErrorSite::RendererPublishLayout, context);
}

static void CreateDescriptorObjects(VulkanContext& context, VulkanUiRenderer& renderer) {
	const VkDevice device = context.device;
	if (renderer.descriptors_.set0 == VK_NULL_HANDLE ||
		renderer.descriptors_.set1 == VK_NULL_HANDLE) {
		FlowUi::detail::terminateForFatalError(
			FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	}
	if (renderer.frameResourceCount_ == 0 ||
		renderer.frameResourceCount_ > FlowUi::maximumRendererFramesInFlight)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererConfigurationInvalid,
							  FlowUi::ErrorSite::RendererPublishDescriptors));

	std::array<VkDescriptorPoolSize, 2> poolSizes{};
	poolSizes[0].type = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	poolSizes[0].descriptorCount = renderer.frameResourceCount_;
	poolSizes[1].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
	poolSizes[1].descriptorCount =
		renderer.frameResourceCount_ * (1u + renderer.maxUiImageDescriptors_);

	VkDescriptorPoolCreateInfo poolInfo{};
	poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
	poolInfo.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
	poolInfo.maxSets = renderer.frameResourceCount_ * 2u;
	poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
	poolInfo.pPoolSizes = poolSizes.data();
	vkCheck(vkCreateDescriptorPool(device, &poolInfo, nullptr, &renderer.descriptors_.pool),
			FlowUi::ErrorSite::RendererPublishDescriptors, context);

	renderer.descriptors_.globalsSets.assign(renderer.frameResourceCount_, VK_NULL_HANDLE);
	renderer.descriptors_.texturesSets.assign(renderer.frameResourceCount_, VK_NULL_HANDLE);

	std::vector<VkDescriptorSetLayout> set0Layouts(renderer.frameResourceCount_,
												   renderer.descriptors_.set0);
	VkDescriptorSetAllocateInfo set0AllocInfo{};
	set0AllocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	set0AllocInfo.descriptorPool = renderer.descriptors_.pool;
	set0AllocInfo.descriptorSetCount = renderer.frameResourceCount_;
	set0AllocInfo.pSetLayouts = set0Layouts.data();
	vkCheck(
		vkAllocateDescriptorSets(device, &set0AllocInfo, renderer.descriptors_.globalsSets.data()),
		FlowUi::ErrorSite::RendererPublishDescriptors, context);

	std::vector<VkDescriptorSetLayout> set1Layouts(renderer.frameResourceCount_,
												   renderer.descriptors_.set1);
	VkDescriptorSetAllocateInfo set1AllocInfo{};
	set1AllocInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
	set1AllocInfo.descriptorPool = renderer.descriptors_.pool;
	set1AllocInfo.descriptorSetCount = renderer.frameResourceCount_;
	set1AllocInfo.pSetLayouts = set1Layouts.data();
	vkCheck(
		vkAllocateDescriptorSets(device, &set1AllocInfo, renderer.descriptors_.texturesSets.data()),
		FlowUi::ErrorSite::RendererPublishDescriptors, context);
}

static void CreatePipelineObjects(VulkanContext& context, VulkanUiRenderer& renderer) {
	if (renderer.pipelines_.layout == VK_NULL_HANDLE) {
		FlowUi::detail::terminateForFatalError(
			FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
							  FlowUi::ErrorSite::RendererPublishPipeline));
	}
	CreatePipelines(context, renderer.pipelines_, renderer.targetFormat_, renderer.resources_);
}

static void UpdateInstanceBufferDescriptorForFrame(const VulkanUiRenderer& renderer,
												   VkDevice device, uint32_t frameSlot) {
	if (frameSlot >= renderer.descriptors_.globalsSets.size() ||
		frameSlot >= renderer.frameResources_.size()) {
		return;
	}
	if (renderer.descriptors_.globalsSets[frameSlot] == VK_NULL_HANDLE) {
		return;
	}
	const VulkanUiRenderer::UiFrameResources& instanceBuffer = renderer.frameResources_[frameSlot];
	if (instanceBuffer.nativeBuffer.nativeBuffer == 0) {
		return;
	}

	VkDescriptorBufferInfo ssboInfo{};
	ssboInfo.buffer = NativeHandleFromBits<VkBuffer>(instanceBuffer.nativeBuffer.nativeBuffer);
	ssboInfo.offset = 0;
	ssboInfo.range = instanceBuffer.capacityBytes;

	VkWriteDescriptorSet write{};
	write.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
	write.dstSet = renderer.descriptors_.globalsSets[frameSlot];
	write.dstBinding = 0;
	write.dstArrayElement = 0;
	write.descriptorCount = 1;
	write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	write.pBufferInfo = &ssboInfo;
	vkUpdateDescriptorSets(device, 1, &write, 0, nullptr);
}

/** Publish a new immutable native binding generation whenever its root resources change. */
static void PublishBindingGeneration(
	VulkanContext& context, VulkanUiRenderer& renderer, storage::ImageViewHandle atlasView,
	storage::SamplerHandle atlasSampler, storage::TextureHandle atlasTexture = {},
	uint32_t atlasTextureRevision = 0, VkImageView overrideView = VK_NULL_HANDLE,
	VkSampler overrideSampler = VK_NULL_HANDLE, bool additional = false) {
	auto& storageSystem = *renderer.storage_;
	VulkanUiRenderer::Descriptors previous = std::move(renderer.descriptors_);
	renderer.descriptors_ = {.set0 = previous.set0, .set1 = previous.set1};
	storage::NativeObjectGroupHandle<FlowUi::detail::renderer::VulkanBindingGroup> group{};
	storage::RendererBindingHandle endpoint{};
	bool groupReferenceOwned = false;
	try {
		std::vector<storage::ResourceUse> dependencies;
		dependencies.reserve(renderer.frameResources_.size() + 3u);
		dependencies.emplace_back(storage::useOf(renderer.layoutHandle_));
		for (const auto& frameResources : renderer.frameResources_)
			dependencies.emplace_back(storage::useOf(frameResources.instanceBuffer));
		VkImageView nativeAtlasView = VK_NULL_HANDLE;
		VkSampler nativeAtlasSampler = VK_NULL_HANDLE;
		if (atlasTexture) {
			// These registered children are the exact publication captured before native
			// resolution.
			dependencies.emplace_back(storage::useOf(atlasView));
			dependencies.emplace_back(storage::useOf(atlasSampler));
			nativeAtlasView = overrideView;
			nativeAtlasSampler = overrideSampler;
		} else {
			dependencies.emplace_back(storage::useOf(atlasView));
			dependencies.emplace_back(storage::useOf(atlasSampler));
			nativeAtlasView = storageSystem.nativeImageView(atlasView).nativeImageView;
			nativeAtlasSampler = storageSystem.nativeSampler(atlasSampler).nativeSampler;
		}
		if (!nativeAtlasView || !nativeAtlasSampler)
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
								  FlowUi::ErrorSite::RendererPublishDescriptors));
		CreateDescriptorObjects(context, renderer);
		// Allocate bookkeeping copies before transferring the sole pool ownership.
		auto globals = renderer.descriptors_.globalsSets;
		auto textures = renderer.descriptors_.texturesSets;
		FlowUi::detail::renderer::VulkanBindingGroup candidate{
			context.device,
			storageSystem.graphicsDomainIdentity(),
			storageSystem.graphicsDeviceEpoch(),
			std::exchange(renderer.descriptors_.pool, VK_NULL_HANDLE),
			std::move(globals),
			std::move(textures)};
		auto adopted = storageSystem.adoptNativeGroup(
			std::move(candidate), dependencies, renderer.windowId_,
			storageSystem.intern("FlowUi immutable UI binding generation"));
		if (!adopted)
			throw FlowUi::FlowUiException(adopted.error());
		group = *adopted;
		groupReferenceOwned = true;
		const auto* native = storageSystem.nativeGroup(group);
		renderer.descriptors_.pool = native->descriptorPool;
		for (uint32_t frameSlot = 0; frameSlot < renderer.frameResourceCount_; ++frameSlot) {
			UpdateInstanceBufferDescriptorForFrame(renderer, context.device, frameSlot);
			const VkDescriptorImageInfo atlasInfo{nativeAtlasSampler, nativeAtlasView,
												  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
			VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
			write.dstSet = renderer.descriptors_.texturesSets[frameSlot];
			write.dstBinding = 0;
			write.descriptorCount = 1;
			write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			write.pImageInfo = &atlasInfo;
			vkUpdateDescriptorSets(context.device, 1, &write, 0, nullptr);
		}
		endpoint = storageSystem.createRendererBinding(
			{.window = renderer.windowId_,
			 .owner = storage::useOf(group),
			 .framesInFlight = renderer.frameResourceCount_,
			 .bindingCapacity = renderer.maxUiImageDescriptors_,
			 .activateForWindow = !renderer.offscreenTarget_ && !additional});
		storageSystem.releaseNativeGroup(group);
		groupReferenceOwned = false;
		// Primary replacement transfers the window's previous registration automatically.
		if (!additional && renderer.offscreenTarget_ && renderer.descriptorBundleHandle_)
			storageSystem.releaseRendererBinding(renderer.descriptorBundleHandle_);
		renderer.bindingGroupHandle_ = group;
		renderer.descriptorBundleHandle_ = endpoint;
		renderer.nativeDescriptors_ = native;
		renderer.boundAtlasView_ = atlasView;
		renderer.boundAtlasSampler_ = atlasSampler;
		renderer.boundAtlasTexture_ = atlasTexture;
		renderer.boundAtlasTextureRevision_ = atlasTextureRevision;
		renderer.bindingResourcesDirty_ = false;
	} catch (...) {
		if (endpoint) {
			try {
				storageSystem.releaseRendererBinding(endpoint);
			} catch (...) {
				FlowUi::detail::reportErrorEvent(
					{.error = FlowUi::detail::currentExceptionError(
						 FlowUi::ErrorSite::RendererPublishDescriptors),
					 .kind = FlowUi::ErrorEventKind::Reported});
			}
		}
		if (groupReferenceOwned)
			storageSystem.releaseNativeGroup(group);
		else if (!group && renderer.descriptors_.pool)
			vkDestroyDescriptorPool(context.device, renderer.descriptors_.pool, nullptr);
		renderer.descriptors_ = std::move(previous);
		throw;
	}
}

/** Publish an independent inactive endpoint without replacing the window's active generation. */
static PreparedUiBinding CreateAdditionalBindingGeneration(
	VulkanContext& context, VulkanUiRenderer& renderer, uint32_t frameSlot,
	storage::TextureHandle atlasTexture, const storage::ResolvedTextureBinding& source,
	storage::ImageViewHandle atlasView, storage::SamplerHandle atlasSampler) {
	auto previousDescriptors = std::move(renderer.descriptors_);
	const auto previousGroup = renderer.bindingGroupHandle_;
	const auto previousEndpoint = renderer.descriptorBundleHandle_;
	const auto* previousNative = renderer.nativeDescriptors_;
	const auto previousView = renderer.boundAtlasView_;
	const auto previousSampler = renderer.boundAtlasSampler_;
	const auto previousTexture = renderer.boundAtlasTexture_;
	const auto previousRevision = renderer.boundAtlasTextureRevision_;
	const bool previousDirty = renderer.bindingResourcesDirty_;
	renderer.descriptors_ = {.set0 = previousDescriptors.set0, .set1 = previousDescriptors.set1};
	auto restore = [&]() noexcept {
		renderer.descriptors_ = std::move(previousDescriptors);
		renderer.bindingGroupHandle_ = previousGroup;
		renderer.descriptorBundleHandle_ = previousEndpoint;
		renderer.nativeDescriptors_ = previousNative;
		renderer.boundAtlasView_ = previousView;
		renderer.boundAtlasSampler_ = previousSampler;
		renderer.boundAtlasTexture_ = previousTexture;
		renderer.boundAtlasTextureRevision_ = previousRevision;
		renderer.bindingResourcesDirty_ = previousDirty;
	};
	try {
		PublishBindingGeneration(context, renderer, atlasView, atlasSampler, atlasTexture,
								 source.bindingRevision, source.nativeImageView,
								 source.nativeSampler, true);
		const PreparedUiBinding result{renderer.descriptors_.globalsSets[frameSlot],
									   renderer.descriptors_.texturesSets[frameSlot],
									   renderer.descriptorBundleHandle_};
		restore();
		return result;
	} catch (...) {
		restore();
		throw;
	}
}

static void EnsureInstanceBufferCapacity(VulkanUiRenderer& renderer, uint32_t frameSlot,
										 uint64_t requiredBytes) {
	if (requiredBytes == 0)
		return;
	if (!renderer.storage_ || renderer.windowId_ == FlowUi::InvalidWindowId) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	}
	if (frameSlot >= renderer.frameResources_.size()) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::FramePhaseViolation, FlowUi::ErrorSite::RendererPublishDescriptors));
	}

	VulkanUiRenderer::UiFrameResources& slot = renderer.frameResources_[frameSlot];
	if (slot.instanceBuffer && slot.nativeBuffer.nativeBuffer != 0 &&
		slot.capacityBytes >= requiredBytes)
		return;
	if (slot.capacityBytes != 0u && !renderer.allowInstanceGrowth_) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::RendererCapacityExceeded,
			FlowUi::ErrorSite::RendererPublishDescriptors, renderer.windowId_, requiredBytes));
	}

	const uint64_t newSize = FlowUi::detail::growUiInstanceCapacity(
		slot.capacityBytes, requiredBytes, renderer.initialInstanceBytes_);

	storage::BufferDesc desc{};
	desc.size = newSize;
	desc.usage = storage::BufferUsage::Storage;
	desc.memory = storage::MemoryPreference::HostVisible;
	desc.sharing = storage::ResourceSharing::FrameLocal;
	desc.access = storage::AccessMode::CpuWrite;
	desc.persistentlyMapped = true;
	desc.window = renderer.windowId_;
	desc.frameSlot = frameSlot;
	desc.debugName = renderer.storage_->intern("FlowUi UI instance buffer");

	storage::BufferHandle replacement = renderer.storage_->createBuffer(desc);
	try {
		const storage::NativeBufferView replacementNative =
			renderer.storage_->nativeBuffer(replacement);
		if (replacementNative.nativeBuffer == 0 || replacementNative.size < newSize) {
			FlowUi::detail::terminateForFatalError(
				FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
								  FlowUi::ErrorSite::RendererPublishDescriptors));
		}

		const storage::BufferHandle oldHandle = slot.instanceBuffer;
		slot.instanceBuffer = replacement;
		slot.nativeBuffer = replacementNative;
		slot.capacityBytes = newSize;
		renderer.bindingResourcesDirty_ = true;
		replacement = {};
		if (oldHandle)
			renderer.storage_->releaseBuffer(oldHandle);
	} catch (...) {
		if (replacement)
			renderer.storage_->releaseBuffer(replacement);
		throw;
	}
}

static VkPipeline PipelineForType(const VulkanUiRenderer::Pipelines& pipelines_, UiType type) {
	switch (type) {
	case UiType::Solid:
		return pipelines_.solid;
	case UiType::Msdf:
		return pipelines_.msdf;
	case UiType::Textured:
		return pipelines_.textured;
	default:
		return pipelines_.solid;
	}
}

static void FlushRun(VkCommandBuffer commandBuffer, const VulkanUiRenderer& renderer,
					 VkExtent2D extent, const UiRun& run) {
	if (run.instanceCount == 0)
		return;

	const VkRect2D scissor =
		ToVkRect2D(run.scissor, static_cast<int>(extent.width), static_cast<int>(extent.height));
	vkCmdSetScissor(commandBuffer, 0, 1, &scissor);

	const VkPipeline pipeline = PipelineForType(renderer.pipelines_, run.type);
	vkCmdBindPipeline(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);

	UiPushConstants push{};
	push.viewport_width = static_cast<float>(extent.width);
	push.viewport_height = static_cast<float>(extent.height);
	push.instance_base_index = run.firstInstance;
	push.primitive_coverage_width_scale = renderer.primitive_coverage_width_scale_;
	vkCmdPushConstants(commandBuffer, renderer.pipelines_.layout,
					   VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
					   static_cast<uint32_t>(sizeof(UiPushConstants)), &push);

	vkCmdDraw(commandBuffer, 4, run.instanceCount, 0, 0);
}

} // namespace

FlowUi::Result<float> FlowUi::detail::resolve_primitive_coverage_width_scale(
	const PrimitiveAntialiasingConfig& config) noexcept {
	if (!std::isfinite(config.coverage_width_scale) || config.coverage_width_scale <= 0.0f) {
		return unexpectedError(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::RendererInitialize));
	}
	return config.enabled ? config.coverage_width_scale : 0.0f;
}

namespace {
[[nodiscard]] constexpr UiType nativeUiType(FlowUi::detail::render::PrimitiveKind kind) noexcept {
	using FlowUi::detail::render::PrimitiveKind;
	if (kind == PrimitiveKind::Glyph)
		return UiType::Msdf;
	if (kind == PrimitiveKind::Image)
		return UiType::Textured;
	return UiType::Solid;
}

static_assert(offsetof(UiInstance, h) - offsetof(UiInstance, x) == 3u * sizeof(float));
static_assert(offsetof(UiInstance, r3) - offsetof(UiInstance, r0) == 3u * sizeof(float));
static_assert(offsetof(UiInstance, borderB) - offsetof(UiInstance, borderL) == 3u * sizeof(float));
static_assert(offsetof(UiInstance, uv1y) - offsetof(UiInstance, uv0x) == 3u * sizeof(float));
static_assert(sizeof(FlowUi::detail::render::RenderRect) == 4u * sizeof(float));
static_assert(sizeof(FlowUi::detail::render::UvRect) == 4u * sizeof(float));

template <FlowUi::detail::render::PrimitiveKind Kind>
void packPrimitiveRange(std::span<const FlowUi::detail::render::RenderPrimitive> primitives,
						std::span<const FlowUi::detail::render::PacketResource> resources,
						std::span<const storage::BindingHotRecord> textureBindings,
						std::span<UiInstance> instances) noexcept {
	namespace render = FlowUi::detail::render;
	size_t primitiveIndex = 0u;
	for (const render::RenderPrimitive& primitive : primitives) {
		UiInstance& encoded = instances[primitiveIndex++];
		encoded.type = static_cast<uint32_t>(nativeUiType(Kind));
		// These are private Vulkan representation copies, not a shared packet/shader ABI.
		// Use complete-object byte views so each copy remains within its live object.
		const auto nativeBytes = std::as_writable_bytes(std::span{&encoded, size_t{1u}});
		std::memcpy(nativeBytes.data() + offsetof(UiInstance, x), &primitive.bounds,
					sizeof(primitive.bounds));
		std::memcpy(nativeBytes.data() + offsetof(UiInstance, r0), primitive.cornerRadii.data(),
					sizeof(primitive.cornerRadii));
		std::memcpy(nativeBytes.data() + offsetof(UiInstance, borderL),
					primitive.borderWidths.data(), sizeof(primitive.borderWidths));
		std::memcpy(nativeBytes.data() + offsetof(UiInstance, uv0x), &primitive.uv,
					sizeof(primitive.uv));
		encoded.colorRGBA = primitive.colorRgba8;
		encoded.atlasLayer = primitive.atlasLayer;
		encoded._pad0 = 0u;
		uint32_t textureIndex = 0u;
		if constexpr (Kind == render::PrimitiveKind::Glyph)
			encoded.r0 = primitive.distanceRange;
		if constexpr (Kind == render::PrimitiveKind::Image) {
			encoded.solidMode = static_cast<uint32_t>(primitive.tintEnabled);
			if (primitive.samplingFilter == render::SamplingFilter::NearestClamp)
				encoded.solidMode |= 8u;
			else if (primitive.samplingFilter == render::SamplingFilter::LinearClamp)
				encoded.solidMode |= 16u;
			const FlowUi::TextureHandle texture = resources[primitive.resourceIndex].texture;
			if (texture && texture.index < textureBindings.size()) {
				const storage::BindingHotRecord& binding = textureBindings[texture.index];
				if (binding.textureGeneration == texture.generation) {
					textureIndex = binding.descriptorIndex;
				}
			}
		} else
			encoded.solidMode = static_cast<uint32_t>(primitive.border);
		encoded.texIndex = textureIndex;
	}
}

[[nodiscard]] bool equalClip(const RectF& left,
							 const FlowUi::detail::render::RenderRect& right) noexcept {
	return left.x == right.x && left.y == right.y && left.w == right.width &&
		   left.h == right.height;
}

[[nodiscard]] uint32_t resourceBundle(const FlowUi::detail::render::RenderPrimitive& primitive,
									  std::span<const uint32_t> resourceBundles) noexcept {
	if (primitive.kind != FlowUi::detail::render::PrimitiveKind::Glyph)
		return 0u;
	return resourceBundles.empty() ? primitive.resourceIndex + 1u
								   : resourceBundles[primitive.resourceIndex];
}

/** Count adjacent native compatibility transitions independently of semantic clip count. */
[[nodiscard]] uint32_t countNativeRuns(const FlowUi::detail::render::RenderPacket& packet,
									   std::span<const uint32_t> resourceBundles = {}) noexcept {
	uint32_t count = 0u;
	UiRun previous{};
	for (const auto& interval : packet.clipIntervals) {
		for (uint32_t offset = 0u; offset < interval.primitiveCount; ++offset) {
			const auto& primitive = packet.primitives[interval.firstPrimitive + offset];
			const auto type = nativeUiType(primitive.kind);
			const auto bundle = resourceBundle(primitive, resourceBundles);
			if (count == 0u || previous.type != type || previous.bindingBundleIndex != bundle ||
				!equalClip(previous.scissor, interval.clip)) {
				++count;
				previous = {
					type,
					{interval.clip.x, interval.clip.y, interval.clip.width, interval.clip.height},
					0u,
					0u,
					bundle};
			}
		}
	}
	return count;
}

[[nodiscard]] uint32_t
packValidatedUiPacket(const FlowUi::detail::render::RenderPacket& packet,
					  std::span<const storage::BindingHotRecord> textureBindings,
					  std::span<UiInstance> instances, std::span<UiRun> runs,
					  std::span<const uint32_t> resourceBundles = {}) noexcept {
	namespace render = FlowUi::detail::render;
	uint32_t runCount = 0u;
	for (const auto& interval : packet.clipIntervals) {
		for (uint32_t offset = 0u; offset < interval.primitiveCount; ++offset) {
			const uint32_t primitiveIndex = interval.firstPrimitive + offset;
			const auto& primitive = packet.primitives[primitiveIndex];
			const auto source = packet.primitives.subspan(primitiveIndex, 1u);
			const auto destination = instances.subspan(primitiveIndex, 1u);
			switch (primitive.kind) {
			case render::PrimitiveKind::Shape:
				packPrimitiveRange<render::PrimitiveKind::Shape>(source, packet.resources,
																 textureBindings, destination);
				break;
			case render::PrimitiveKind::Glyph:
				packPrimitiveRange<render::PrimitiveKind::Glyph>(source, packet.resources,
																 textureBindings, destination);
				break;
			case render::PrimitiveKind::Image:
				packPrimitiveRange<render::PrimitiveKind::Image>(source, packet.resources,
																 textureBindings, destination);
				break;
			}
			const auto type = nativeUiType(primitive.kind);
			const auto bundle = resourceBundle(primitive, resourceBundles);
			if (runCount == 0u || runs[runCount - 1u].type != type ||
				runs[runCount - 1u].bindingBundleIndex != bundle ||
				!equalClip(runs[runCount - 1u].scissor, interval.clip)) {
				runs[runCount++] = {
					type,
					{interval.clip.x, interval.clip.y, interval.clip.width, interval.clip.height},
					primitiveIndex,
					1u,
					bundle};
			} else {
				++runs[runCount - 1u].instanceCount;
			}
		}
	}
	return runCount;
}
} // namespace

FlowUi::Status FlowUi::detail::encodeUiPacket(
	const render::RenderPacket& packet, std::span<const storage::BindingHotRecord> textureBindings,
	std::span<UiInstance> instances, std::span<UiRun> runs, uint32_t* runCount) noexcept {
	const Status valid = render::validateRenderPacket(packet);
	if (!valid)
		return valid;
	const uint32_t requiredRuns = countNativeRuns(packet);
	if (instances.size() < packet.primitives.size() || runs.size() < requiredRuns)
		return unexpectedError(
			makeError(ErrorCode::RendererCapacityExceeded, ErrorSite::RendererConvertCommands));
	const auto actualRuns = packValidatedUiPacket(packet, textureBindings, instances, runs);
	if (runCount)
		*runCount = actualRuns;
	return {};
}

uint64_t FlowUi::detail::growUiInstanceCapacity(uint64_t currentBytes, uint64_t requiredBytes,
												uint64_t initialBytes) {
	if (requiredBytes == 0)
		return currentBytes;
	uint64_t result = currentBytes > 0 ? currentBytes : std::max<uint64_t>(initialBytes, 1u);
	while (result < requiredBytes) {
		const uint64_t increment = std::max<uint64_t>(1u, result / 2u);
		if (increment > std::numeric_limits<uint64_t>::max() - result) {
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
								  FlowUi::ErrorSite::RendererConvertCommands));
		}
		result += increment;
	}
	return result;
}

void destroySharedUiByteResources(storage::ActiveStorageSystem& storageSystem,
								  SharedUiByteResources& resources) noexcept {
	try {
		if (resources.placeholderFontView)
			storageSystem.releaseImageView(resources.placeholderFontView);
	} catch (...) {}
	try {
		if (resources.placeholderUiView)
			storageSystem.releaseImageView(resources.placeholderUiView);
	} catch (...) {}
	try {
		if (resources.placeholderFontImage)
			storageSystem.releaseImage(resources.placeholderFontImage);
	} catch (...) {}
	try {
		if (resources.placeholderUiImage)
			storageSystem.releaseImage(resources.placeholderUiImage);
	} catch (...) {}
	try {
		if (resources.linearSampler)
			storageSystem.releaseSampler(resources.linearSampler);
	} catch (...) {}
	try {
		if (resources.missing_texture_sampler)
			storageSystem.releaseSampler(resources.missing_texture_sampler);
	} catch (...) {}
	try {
		if (resources.quadBuffer)
			storageSystem.releaseBuffer(resources.quadBuffer);
	} catch (...) {}
	resources = {};
}

void initSharedUiByteResources(storage::ActiveStorageSystem& storageSystem,
							   SharedUiByteResources& resources) {
	destroySharedUiByteResources(storageSystem, resources);
	std::array<storage::BlobHandle, 3> uploadBlobs{};
	try {
		const std::array<UiQuadVertex, 4> quadVertices = {
			UiQuadVertex{0.0f, 0.0f, 0.0f, 0.0f},
			UiQuadVertex{1.0f, 0.0f, 1.0f, 0.0f},
			UiQuadVertex{0.0f, 1.0f, 0.0f, 1.0f},
			UiQuadVertex{1.0f, 1.0f, 1.0f, 1.0f},
		};
		storage::BufferDesc quadDesc{};
		quadDesc.size = sizeof(quadVertices);
		quadDesc.usage = storage::BufferUsage::Vertex | storage::BufferUsage::TransferDestination;
		quadDesc.memory = storage::MemoryPreference::DeviceLocal;
		quadDesc.debugName = storageSystem.intern("FlowUi shared UI quad");
		resources.quadBuffer = storageSystem.createBuffer(quadDesc);

		storage::ImageDesc fontImageDesc{};
		fontImageDesc.format = storage::PixelFormat::Rgba8Unorm;
		fontImageDesc.type = storage::ImageType::Image2DArray;
		fontImageDesc.usage =
			storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination;
		fontImageDesc.memory = storage::MemoryPreference::DeviceLocal;
		fontImageDesc.debugName = storageSystem.intern("FlowUi placeholder font image");
		resources.placeholderFontImage = storageSystem.createImage(fontImageDesc);
		storage::ImageViewDesc fontViewDesc{};
		fontViewDesc.type = storage::ImageType::Image2DArray;
		fontViewDesc.debugName = storageSystem.intern("FlowUi placeholder font view");
		resources.placeholderFontView =
			storageSystem.createImageView(resources.placeholderFontImage, fontViewDesc);

		storage::ImageDesc uiImageDesc{};
		const auto missing_texture = FlowUi::defaults::missing_texture();
		uiImageDesc.width = missing_texture.width;
		uiImageDesc.height = missing_texture.height;
		uiImageDesc.format = storage::PixelFormat::Rgba8Srgb;
		uiImageDesc.usage = storage::ImageUsage::Sampled | storage::ImageUsage::TransferDestination;
		uiImageDesc.memory = storage::MemoryPreference::DeviceLocal;
		uiImageDesc.debugName = storageSystem.intern("FlowUi placeholder UI image");
		resources.placeholderUiImage = storageSystem.createImage(uiImageDesc);
		storage::ImageViewDesc uiViewDesc{};
		uiViewDesc.format = storage::PixelFormat::Rgba8Srgb;
		uiViewDesc.debugName = storageSystem.intern("FlowUi placeholder UI view");
		resources.placeholderUiView =
			storageSystem.createImageView(resources.placeholderUiImage, uiViewDesc);

		storage::SamplerDesc samplerDesc{};
		samplerDesc.debugName = storageSystem.intern("FlowUi shared linear sampler");
		resources.linearSampler = storageSystem.acquireSampler(samplerDesc);
		storage::SamplerDesc missing_texture_sampler_desc{};
		missing_texture_sampler_desc.debugName =
			storageSystem.intern("FlowUi missing texture sampler");
		missing_texture_sampler_desc.minFilter = storage::FilterMode::Nearest;
		missing_texture_sampler_desc.magFilter = storage::FilterMode::Nearest;
		resources.missing_texture_sampler =
			storageSystem.acquireSampler(missing_texture_sampler_desc);

		uploadBlobs[0] =
			storageSystem.createBlob(std::as_bytes(std::span<const UiQuadVertex>(quadVertices)),
									 storageSystem.intern("FlowUi quad upload"));
		const std::array<std::byte, 4> transparentPixel{};
		uploadBlobs[1] = storageSystem.createBlob(
			transparentPixel, storageSystem.intern("FlowUi font placeholder upload"));
		uploadBlobs[2] = storageSystem.createBlob(
			missing_texture.bytes, storageSystem.intern("FlowUi missing texture upload"));

		(void)storageSystem.enqueueUpload(storage::UploadRequest{
			.byteCount = sizeof(quadVertices),
			.source = uploadBlobs[0],
			.destinationBuffer = resources.quadBuffer,
			.destination = storage::UploadDestination::Buffer,
		});
		(void)storageSystem.enqueueUpload(storage::UploadRequest{
			.byteCount = transparentPixel.size(),
			.source = uploadBlobs[1],
			.destinationImage = resources.placeholderFontImage,
			.destination = storage::UploadDestination::Image,
		});
		(void)storageSystem.enqueueUpload(storage::UploadRequest{
			.byteCount = missing_texture.bytes.size(),
			.imageRegion = {.width = missing_texture.width, .height = missing_texture.height},
			.source = uploadBlobs[2],
			.destinationImage = resources.placeholderUiImage,
			.destination = storage::UploadDestination::Image,
		});
		for (const storage::BlobHandle blob : uploadBlobs)
			storageSystem.releaseBlob(blob);
		uploadBlobs = {};
		storageSystem.collect();

		const storage::NativeBufferView quadNative =
			storageSystem.nativeBuffer(resources.quadBuffer);
		const storage::NativeImageViewInfo fontViewNative =
			storageSystem.nativeImageView(resources.placeholderFontView);
		const storage::NativeImageViewInfo uiViewNative =
			storageSystem.nativeImageView(resources.placeholderUiView);
		const storage::NativeSamplerInfo samplerNative =
			storageSystem.nativeSampler(resources.linearSampler);
		const auto missing_texture_sampler_native =
			storageSystem.nativeSampler(resources.missing_texture_sampler);
		if (quadNative.nativeBuffer == 0 || fontViewNative.nativeImageView == 0 ||
			uiViewNative.nativeImageView == 0 || samplerNative.nativeSampler == 0 ||
			missing_texture_sampler_native.nativeSampler == 0) {
			FlowUi::detail::terminateForFatalError(
				FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
								  FlowUi::ErrorSite::RendererConvertCommands));
		}
		resources.nativeQuadBuffer = NativeHandleFromBits<VkBuffer>(quadNative.nativeBuffer);
		resources.nativePlaceholderFontView =
			NativeHandleFromBits<VkImageView>(fontViewNative.nativeImageView);
		resources.nativePlaceholderUiView =
			NativeHandleFromBits<VkImageView>(uiViewNative.nativeImageView);
		resources.nativeLinearSampler =
			NativeHandleFromBits<VkSampler>(samplerNative.nativeSampler);
	} catch (...) {
		for (const storage::BlobHandle blob : uploadBlobs) {
			try {
				if (blob)
					storageSystem.releaseBlob(blob);
			} catch (...) {}
		}
		destroySharedUiByteResources(storageSystem, resources);
		try {
			storageSystem.collect();
		} catch (...) {}
		throw;
	}
}

void VulkanUiRenderer::init(const FlowUi::VulkanConfig& vulkanConfig,
							const FlowUi::UiConfig& uiConfig, VulkanContext& vk,
							VkFormat swapFormat, storage::ActiveStorageSystem& storageSystem,
							FlowUi::WindowId windowId, const SharedUiByteResources& sharedResources,
							uint64_t initialInstanceBytes, uint32_t textureDescriptorCapacity,
							bool allowInstanceGrowth, const FlowUi::ResourceConfig& resources,
							bool offscreenTarget) {
	if (const auto valid = FlowUi::detail::renderer::validateRendererConfiguration(vulkanConfig);
		!valid)
		throw FlowUi::FlowUiException(valid.error());
	const auto coverage_width_scale =
		FlowUi::detail::resolve_primitive_coverage_width_scale(uiConfig.primitive_antialiasing);
	if (!coverage_width_scale) {
		throw FlowUi::FlowUiException(coverage_width_scale.error());
	}
	if (vk.device == VK_NULL_HANDLE || vk.allocator == nullptr) {
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
														FlowUi::ErrorSite::RendererInitialize));
	}
	if (swapFormat == VK_FORMAT_UNDEFINED) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererConfigurationInvalid,
							  FlowUi::ErrorSite::RendererInitialize));
	}

	destroy(vk, storageSystem);

	try {
		resources_ = resources;
		offscreenTarget_ = offscreenTarget;
		primitive_coverage_width_scale_ = *coverage_width_scale;
		storage_ = &storageSystem;
		windowId_ = windowId;
		sharedByteResources_ = &sharedResources;
		initialInstanceBytes_ = std::max<uint64_t>(1u, initialInstanceBytes);
		allowInstanceGrowth_ = allowInstanceGrowth;
		maxUiImageDescriptors_ = textureDescriptorCapacity;
		if (maxUiImageDescriptors_ != kDefaultMaxUiImageDescriptors) {
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererConfigurationInvalid,
								  FlowUi::ErrorSite::RendererInitialize));
		}
		VkPhysicalDeviceDescriptorIndexingProperties indexingProperties{};
		indexingProperties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES;
		VkPhysicalDeviceProperties2 properties{};
		properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2;
		properties.pNext = &indexingProperties;
		vkGetPhysicalDeviceProperties2(vk.phys, &properties);
		const uint32_t requiredSampledImages = maxUiImageDescriptors_ + 1u; // font atlas + UI array
		const uint32_t supportedSampledImages = std::min({
			properties.properties.limits.maxPerStageDescriptorSampledImages,
			properties.properties.limits.maxDescriptorSetSampledImages,
			indexingProperties.maxPerStageDescriptorUpdateAfterBindSampledImages,
			indexingProperties.maxDescriptorSetUpdateAfterBindSampledImages,
		});
		if (requiredSampledImages > supportedSampledImages) {
			throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::VulkanFeatureMissing,
															FlowUi::ErrorSite::RendererInitialize));
		}
		targetFormat_ = swapFormat;
		frameResourceCount_ = vulkanConfig.framesInFlight;
		frameResources_.assign(frameResourceCount_, UiFrameResources{});
		bindingResourcesDirty_ = true;

		for (uint32_t frameSlot = 0u; frameSlot < frameResourceCount_; ++frameSlot) {
			EnsureInstanceBufferCapacity(*this, frameSlot, initialInstanceBytes_);
		}

		auto& cache = sharedResources.rendererCache;
		layoutHandle_ = cache.acquireLayout(storageSystem, kUiRendererLayoutKey);
		if (!layoutHandle_) {
			try {
				CreateLayoutObjects(vk, *this);
			} catch (...) {
				DestroyPipelineObjects(vk.device, pipelines_);
				DestroyDescriptorObjects(vk.device, descriptors_);
				throw;
			}
			FlowUi::detail::renderer::VulkanLayoutGroup candidate{
				vk.device,
				storageSystem.graphicsDomainIdentity(),
				storageSystem.graphicsDeviceEpoch(),
				std::exchange(descriptors_.set0, VK_NULL_HANDLE),
				std::exchange(descriptors_.set1, VK_NULL_HANDLE),
				std::exchange(pipelines_.layout, VK_NULL_HANDLE)};
			layoutHandle_ =
				cache
					.publishLayout(storageSystem, kUiRendererLayoutKey, std::move(candidate),
								   storageSystem.intern("FlowUi UI renderer layout"))
					.handle;
		}
		nativeLayout_ = storageSystem.nativeGroup(layoutHandle_);
		if (!nativeLayout_ || !nativeLayout_->valid())
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
								  FlowUi::ErrorSite::RendererInitialize));
		descriptors_.set0 = nativeLayout_->globalsSetLayout;
		descriptors_.set1 = nativeLayout_->texturesSetLayout;
		pipelines_.layout = nativeLayout_->pipelineLayout;

		const FlowUi::detail::renderer::VulkanPipelineKey pipelineKey{
			.layout = layoutHandle_,
			.shaderSetFingerprint = kUiShaderSetFingerprint,
			.nativeColorFormat = targetFormat_,
			.sampleCount = 1,
			.pipelineStateRevision = kUiPipelineStateRevision};
		pipelineBundleHandle_ = cache.acquirePipelines(storageSystem, pipelineKey);
		if (!pipelineBundleHandle_) {
			try {
				CreatePipelineObjects(vk, *this);
			} catch (...) {
				DestroyPipelines(vk.device, pipelines_);
				throw;
			}
			FlowUi::detail::renderer::VulkanPipelineGroup candidate{
				vk.device,
				storageSystem.graphicsDomainIdentity(),
				storageSystem.graphicsDeviceEpoch(),
				pipelines_.layout,
				{std::exchange(pipelines_.solid, VK_NULL_HANDLE),
				 std::exchange(pipelines_.msdf, VK_NULL_HANDLE),
				 std::exchange(pipelines_.textured, VK_NULL_HANDLE)}};
			pipelineBundleHandle_ =
				cache
					.publishPipelines(storageSystem, pipelineKey, std::move(candidate),
									  storageSystem.intern("FlowUi UI renderer pipelines"))
					.handle;
		}
		nativePipelineBundle_ = storageSystem.nativeGroup(pipelineBundleHandle_);
		if (!nativePipelineBundle_ || !nativePipelineBundle_->valid())
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
								  FlowUi::ErrorSite::RendererInitialize));
		pipelines_.solid = nativePipelineBundle_->pipelines[0];
		pipelines_.msdf = nativePipelineBundle_->pipelines[1];
		pipelines_.textured = nativePipelineBundle_->pipelines[2];

		PublishBindingGeneration(vk, *this, sharedResources.placeholderFontView,
								 sharedResources.linearSampler);
	} catch (...) {
		destroy(vk, storageSystem);
		throw;
	}
}

void VulkanUiRenderer::initCommonTarget(VulkanContext& context, const VulkanUiRenderer& source) {
	if (!source.storage_ || !source.sharedByteResources_)
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
														FlowUi::ErrorSite::RendererInitialize));
	FlowUi::VulkanConfig configuration{};
	configuration.framesInFlight = source.frameResourceCount_;
	FlowUi::UiConfig uiConfiguration{};
	uiConfiguration.primitive_antialiasing.enabled = source.primitive_coverage_width_scale_ > 0.0f;
	uiConfiguration.primitive_antialiasing.coverage_width_scale =
		std::max(1.0f, source.primitive_coverage_width_scale_);
	init(configuration, uiConfiguration, context, VK_FORMAT_R8G8B8A8_SRGB, *source.storage_,
		 source.windowId_, *source.sharedByteResources_, source.initialInstanceBytes_,
		 source.maxUiImageDescriptors_, source.allowInstanceGrowth_, source.resources_, true);
}

void VulkanUiRenderer::destroy(VulkanContext& vk, storage::ActiveStorageSystem& storageSystem,
							   storage::SubmissionSerial lastUse) {
	boundAtlasView_ = {};
	boundAtlasSampler_ = {};
	boundAtlasTexture_ = {};
	boundAtlasTextureRevision_ = 0;
	bindingResourcesDirty_ = true;
	frameResourceCount_ = 1u;

	if (storage_ &&
		(&storageSystem != storage_ || (nativeLayout_ && nativeLayout_->device != vk.device)))
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
														FlowUi::ErrorSite::RendererInitialize));
	if (descriptorBundleHandle_) {
		storageSystem.releaseRendererBinding(descriptorBundleHandle_, lastUse);
		descriptorBundleHandle_ = {};
	}
	if (pipelineBundleHandle_) {
		storageSystem.releaseNativeGroup(pipelineBundleHandle_, lastUse);
		pipelineBundleHandle_ = {};
	}
	if (layoutHandle_) {
		storageSystem.releaseNativeGroup(layoutHandle_, lastUse);
		layoutHandle_ = {};
	}
	nativeDescriptors_ = nullptr;
	nativePipelineBundle_ = nullptr;
	nativeLayout_ = nullptr;
	bindingGroupHandle_ = {};
	pipelines_ = Pipelines{};
	descriptors_ = Descriptors{};

	for (UiFrameResources& frame : frameResources_) {
		if (frame.instanceBuffer) {
			storageSystem.releaseBuffer(frame.instanceBuffer);
			frame.instanceBuffer = {};
		}
	}
	frameResources_.clear();

	targetFormat_ = VK_FORMAT_UNDEFINED;
	sharedByteResources_ = nullptr;
	storage_ = nullptr;
	windowId_ = FlowUi::InvalidWindowId;
	allowInstanceGrowth_ = true;
	primitive_coverage_width_scale_ = 1.0f;
}

void VulkanUiRenderer::onSwapchainFormatChanged(VulkanContext& vk, VkFormat newFormat,
												storage::SubmissionSerial lastUse) {
	if (vk.device == VK_NULL_HANDLE || newFormat == VK_FORMAT_UNDEFINED) {
		return;
	}
	if (newFormat == targetFormat_ && pipelines_.solid != VK_NULL_HANDLE &&
		pipelines_.msdf != VK_NULL_HANDLE && pipelines_.textured != VK_NULL_HANDLE) {
		return;
	}

	if (!storage_ || !layoutHandle_) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
							  FlowUi::ErrorSite::RendererCreateWindowResources));
	}
	const FlowUi::detail::renderer::VulkanPipelineKey key{
		.layout = layoutHandle_,
		.shaderSetFingerprint = kUiShaderSetFingerprint,
		.nativeColorFormat = newFormat,
		.sampleCount = 1,
		.pipelineStateRevision = kUiPipelineStateRevision};
	auto& cache = sharedByteResources_->rendererCache;
	auto replacement = cache.acquirePipelines(*storage_, key);
	if (!replacement) {
		Pipelines candidatePipelines{};
		candidatePipelines.layout = pipelines_.layout;
		try {
			CreatePipelines(vk, candidatePipelines, newFormat, resources_);
		} catch (...) {
			DestroyPipelines(vk.device, candidatePipelines);
			throw;
		}
		FlowUi::detail::renderer::VulkanPipelineGroup candidate{
			vk.device,
			storage_->graphicsDomainIdentity(),
			storage_->graphicsDeviceEpoch(),
			pipelines_.layout,
			{std::exchange(candidatePipelines.solid, VK_NULL_HANDLE),
			 std::exchange(candidatePipelines.msdf, VK_NULL_HANDLE),
			 std::exchange(candidatePipelines.textured, VK_NULL_HANDLE)}};
		replacement = cache
						  .publishPipelines(*storage_, key, std::move(candidate),
											storage_->intern("FlowUi UI renderer pipelines"))
						  .handle;
	}
	const auto* native = storage_->nativeGroup(replacement);
	if (!native || !native->valid()) {
		storage_->releaseNativeGroup(replacement, lastUse);
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
							  FlowUi::ErrorSite::RendererCreateWindowResources));
	}
	const auto previous = pipelineBundleHandle_;
	pipelineBundleHandle_ = replacement;
	nativePipelineBundle_ = native;
	targetFormat_ = newFormat;
	pipelines_.solid = native->pipelines[0];
	pipelines_.msdf = native->pipelines[1];
	pipelines_.textured = native->pipelines[2];
	if (previous)
		storage_->releaseNativeGroup(previous, lastUse);
}

void VulkanUiRenderer::applyTextureBindings(VkDevice device, uint32_t frameSlot,
											const storage::PreparedTextureBindings& prepared,
											VkDescriptorSet targetSet) {
	if (frameSlot >= descriptors_.texturesSets.size() || prepared.epoch == 0) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::FramePhaseViolation, FlowUi::ErrorSite::RendererPublishDescriptors));
	}
	if (prepared.requiredDescriptorCapacity > maxUiImageDescriptors_ ||
		prepared.dirtyBindings.size() > maxUiImageDescriptors_) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	}
	std::array<VkDescriptorImageInfo, kDefaultMaxUiImageDescriptors> infos{};
	std::array<VkWriteDescriptorSet, kDefaultMaxUiImageDescriptors> writes{};
	const auto appliedBindings = prepared.dirtyBindings;
	for (size_t i = 0; i < appliedBindings.size(); ++i) {
		const storage::DescriptorWriteRecord& binding = appliedBindings[i];
		if (binding.descriptorIndex >= maxUiImageDescriptors_ || binding.nativeImageView == 0 ||
			binding.nativeSampler == 0) {
			FlowUi::detail::terminateForFatalError(
				FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
								  FlowUi::ErrorSite::RendererPublishDescriptors));
		}
		infos[i] = VkDescriptorImageInfo{
			.sampler = NativeHandleFromBits<VkSampler>(binding.nativeSampler),
			.imageView = NativeHandleFromBits<VkImageView>(binding.nativeImageView),
			.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
		};
		writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
		writes[i].dstSet = targetSet ? targetSet : descriptors_.texturesSets[frameSlot];
		writes[i].dstBinding = 1;
		writes[i].dstArrayElement = binding.descriptorIndex;
		writes[i].descriptorCount = 1;
		writes[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[i].pImageInfo = &infos[i];
	}
	if (!appliedBindings.empty()) {
		vkUpdateDescriptorSets(device, static_cast<uint32_t>(appliedBindings.size()), writes.data(),
							   0, nullptr);
	}
}

PreparedUiFrame
VulkanUiRenderer::prepareFrame(VulkanContext& context, storage::ActiveStorageSystem& storageSystem,
							   const storage::FrameToken& frame,
							   const FlowUi::detail::render::PacketTarget& expectedTarget,
							   FlowUi::detail::render::RenderInput input
#if FLOW_UI_DEV_MODE
							   ,
							   FlowUi::devSystems::DevTimingRecorder* timingRecorder
#endif
) {
	namespace render = FlowUi::detail::render;
#if FLOW_UI_DEV_MODE
	FLOWUI_DEV_TIMING_ZONE_IF(timingRecorder, FlowUi::devSystems::TimingCategory::RendererCpu,
							  FlowUi::devSystems::TimingZoneRole::Work, "flowui.renderer.prepare");
#endif
	const uint32_t frameSlot = frame.frameSlot;
	if (!frame || &storageSystem != storage_ || frame.window != windowId_ ||
		expectedTarget.domainIdentity != frame.domainIdentity ||
		expectedTarget.window != frame.window || expectedTarget.frameEpoch != frame.epoch ||
		!expectedTarget.extent.drawable() || !nativeLayout_ ||
		nativeLayout_->device != context.device ||
		nativeLayout_->graphicsDomainIdentity() != storageSystem.graphicsDomainIdentity() ||
		nativeLayout_->graphicsDeviceEpoch() != storageSystem.graphicsDeviceEpoch() ||
		frameSlot >= frameResources_.size() || frameSlot >= descriptors_.globalsSets.size() ||
		frameSlot >= descriptors_.texturesSets.size() ||
		expectedTarget.extent.width > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
		expectedTarget.extent.height > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
							  FlowUi::ErrorSite::RendererConvertCommands));

	// Admit the active mutable storage epoch before native allocations or descriptor writes.
	auto arena = storageSystem.frameArena(frame, storage::MemoryClass::FrameTransient);
	size_t instanceCapacity = 0u;
	size_t resourceCapacity = 0u;
	for (const auto& layer : input.layers) {
		const auto& packet = layer.view();
		if (const auto valid = render::validatePacketTarget(packet, expectedTarget); !valid)
			throw FlowUi::FlowUiException(valid.error());
		instanceCapacity = CheckedSizeAdd(instanceCapacity, packet.primitives.size());
		resourceCapacity = CheckedSizeAdd(resourceCapacity, packet.resources.size());
	}
	if (instanceCapacity > std::numeric_limits<uint32_t>::max() ||
		resourceCapacity >= std::numeric_limits<uint32_t>::max() ||
		instanceCapacity > std::numeric_limits<uint64_t>::max() / sizeof(UiInstance))
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererConvertCommands));
	if (instanceCapacity == 0u)
		return {.epoch = frame.epoch, .originatingFrameSlot = frameSlot};

	const uint64_t requiredBytes = static_cast<uint64_t>(instanceCapacity) * sizeof(UiInstance);
	EnsureInstanceBufferCapacity(*this, frameSlot, requiredBytes);
	if (bindingResourcesDirty_ || boundAtlasView_ != sharedByteResources_->placeholderFontView ||
		boundAtlasSampler_ != sharedByteResources_->linearSampler || boundAtlasTexture_ ||
		boundAtlasTextureRevision_ != 0u)
		PublishBindingGeneration(context, *this, sharedByteResources_->placeholderFontView,
								 sharedByteResources_->linearSampler);

	std::vector<storage::TextureHandle> colorTextures;
	colorTextures.reserve(resourceCapacity);
	for (const auto& layer : input.layers)
		for (const auto& resource : layer.view().resources)
			if (resource.role == render::PacketResourceRole::ColorTexture)
				colorTextures.emplace_back(resource.texture);

	auto bindings = arena.allocateArray<PreparedUiBinding>(CheckedSizeAdd(resourceCapacity, 1u));
	auto resourceBundles = arena.allocateArray<uint32_t>(resourceCapacity);
	auto runs = arena.allocateArray<UiRun>(instanceCapacity);
	if (bindings.size() != resourceCapacity + 1u || resourceBundles.size() != resourceCapacity ||
		runs.size() != instanceCapacity)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererConvertCommands));
	bindings[0] = {descriptors_.globalsSets[frameSlot], descriptors_.texturesSets[frameSlot],
				   descriptorBundleHandle_};
	const auto colorBindings =
		storageSystem.prepareTextureBindings(frame, colorTextures, descriptorBundleHandle_);
	applyTextureBindings(context.device, frameSlot, colorBindings);
	storageSystem.acknowledgeTextureBindings(frame, colorBindings.dirtyBindings,
											 descriptorBundleHandle_);
	const std::array rendererUses{
		storage::useOf(layoutHandle_), storage::useOf(pipelineBundleHandle_),
		storage::useOf(descriptorBundleHandle_), storage::useOf(sharedByteResources_->quadBuffer)};
	storageSystem.trackUses(frame, rendererUses);

	uint32_t bindingCount = 1u;
	size_t resourceOffset = 0u;
	for (const auto& layer : input.layers) {
		for (const auto& resource : layer.view().resources) {
			resourceBundles[resourceOffset++] = 0u;
			if (resource.role != render::PacketResourceRole::GlyphDistanceFieldAtlas)
				continue;
			const auto metadata = storageSystem.textureMetadata(resource.texture);
			if (metadata.viewType != storage::ImageType::Image2DArray ||
				metadata.format != storage::PixelFormat::Rgba8Unorm ||
				metadata.arrayLayerCount < resource.logicalLayerCount)
				throw FlowUi::FlowUiException(
					FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
									  FlowUi::ErrorSite::RendererConvertCommands));
			const auto source = storageSystem.nativeTextureSource(resource.texture);
			if (!source || source->unacceptedTransfers != 0u ||
				(source->state != storage::ResourceState::Ready &&
				 source->state != storage::ResourceState::Uploading))
				throw FlowUi::FlowUiException(
					source ? FlowUi::makeError(FlowUi::ErrorCode::StoragePublicationFailed,
											   FlowUi::ErrorSite::RendererConvertCommands)
						   : source.error());
			const std::array atlasUses{storage::useOf(resource.texture),
									   storage::useOf(source->imageView),
									   storage::useOf(source->sampler)};
			storageSystem.trackUses(frame, atlasUses);
			const storage::ResolvedTextureBinding resolved{
				.bindingRevision = source->publicationRevision,
				.state = source->state,
				.format = source->imageDesc.format,
				.nativeImageView = storageSystem.nativeImageView(source->imageView).nativeImageView,
				.nativeSampler = storageSystem.nativeSampler(source->sampler).nativeSampler};
			if (!resolved.nativeImageView || !resolved.nativeSampler)
				throw FlowUi::FlowUiException(
					FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
									  FlowUi::ErrorSite::RendererPublishDescriptors));
			const auto binding =
				CreateAdditionalBindingGeneration(context, *this, frameSlot, resource.texture,
												  resolved, source->imageView, source->sampler);
			struct EndpointOwner {
				storage::ActiveStorageSystem& storageSystem;
				storage::RendererBindingHandle handle;
				~EndpointOwner() noexcept {
					try {
						storageSystem.releaseRendererBinding(handle);
					} catch (...) {
						FlowUi::detail::reportErrorEvent(
							{.error = FlowUi::detail::currentExceptionError(
								 FlowUi::ErrorSite::RendererPublishDescriptors),
							 .kind = FlowUi::ErrorEventKind::Reported});
					}
				}
			} owner{storageSystem, binding.registration};
			const auto prepared =
				storageSystem.prepareTextureBindings(frame, colorTextures, binding.registration);
			applyTextureBindings(context.device, frameSlot, prepared, binding.texturesSet);
			storageSystem.acknowledgeTextureBindings(frame, prepared.dirtyBindings,
													 binding.registration);
			const std::array uses{storage::useOf(binding.registration)};
			storageSystem.trackUses(frame, uses);
			resourceBundles[resourceOffset - 1u] = bindingCount;
			bindings[bindingCount++] = binding;
		}
	}

	const auto write =
		storageSystem.beginBufferWrite(frame, frameResources_[frameSlot].instanceBuffer, 0u,
									   requiredBytes, storage::BufferWriteMode::DirectMapped);
	std::span<UiInstance> instances{reinterpret_cast<UiInstance*>(write.data), instanceCapacity};
	uint32_t instanceCount = 0u;
	uint32_t runCount = 0u;
	resourceOffset = 0u;
	for (const auto& layer : input.layers) {
		const auto& packet = layer.view();
		const auto layerRunCount =
			packValidatedUiPacket(packet, colorBindings.bindingsByTextureIndex,
								  instances.subspan(instanceCount), runs.subspan(runCount),
								  resourceBundles.subspan(resourceOffset, packet.resources.size()));
		for (uint32_t runOffset = 0u; runOffset < layerRunCount; ++runOffset)
			runs[runCount + runOffset].firstInstance += instanceCount;
		instanceCount += static_cast<uint32_t>(packet.primitives.size());
		runCount += layerRunCount;
		resourceOffset += packet.resources.size();
	}
	storageSystem.commitBufferWrite(frame, write, requiredBytes);
	return {.runs = runs.first(runCount),
			.bindings = bindings.first(bindingCount),
			.epoch = frame.epoch,
			.instanceCount = instanceCount,
			.originatingFrameSlot = frameSlot};
}

void VulkanUiRenderer::recordPreparedFrame(VulkanContext& vk, VkCommandBuffer cmd,
										   VkExtent2D extent, VkImageView targetView,
										   uint32_t frameIndex, const PreparedUiFrame& prepared
#if FLOW_UI_DEV_MODE
										   ,
										   FlowUi::devSystems::DevTimingRecorder* timingRecorder,
										   FlowUi::devSystems::GpuTimingCommandContext* gpuTiming
#endif
) {
	if (vk.device == VK_NULL_HANDLE)
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
														FlowUi::ErrorSite::RendererInitialize));
#if FLOW_UI_DEV_MODE
	FLOWUI_DEV_TIMING_ZONE_IF(timingRecorder, FlowUi::devSystems::TimingCategory::RendererCpu,
							  FlowUi::devSystems::TimingZoneRole::Work,
							  "flowui.renderer.record_ui");
#endif
	if (cmd == VK_NULL_HANDLE || targetView == VK_NULL_HANDLE || prepared.instanceCount == 0 ||
		prepared.runs.empty() || prepared.epoch == 0)
		return;
	if (pipelines_.layout == VK_NULL_HANDLE || pipelines_.solid == VK_NULL_HANDLE ||
		!sharedByteResources_)
		return;
	if (frameResourceCount_ == 0u || frameResources_.empty() || descriptors_.globalsSets.empty() ||
		descriptors_.texturesSets.empty())
		return;

	const uint32_t frameSlot = prepared.originatingFrameSlot;
	if (frameSlot >= frameResources_.size() || frameSlot >= descriptors_.globalsSets.size() ||
		frameSlot >= descriptors_.texturesSets.size())
		return;
	if (frameResources_[frameSlot].nativeBuffer.nativeBuffer == 0 ||
		sharedByteResources_->nativeQuadBuffer == VK_NULL_HANDLE)
		return;

#if FLOW_UI_DEV_MODE
	FlowUi::devSystems::GpuCommandTimingZone gpuZone(gpuTiming, cmd,
													 FlowUi::devSystems::gpu_timing_zones::kUiPass);
#endif

	VkRenderingAttachmentInfo colorAttachment{};
	colorAttachment.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
	colorAttachment.imageView = targetView;
	colorAttachment.imageLayout = VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL;
	colorAttachment.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
	colorAttachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;

	VkRenderingInfo renderingInfo{};
	renderingInfo.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
	renderingInfo.renderArea = {{0, 0}, extent};
	renderingInfo.layerCount = 1;
	renderingInfo.colorAttachmentCount = 1;
	renderingInfo.pColorAttachments = &colorAttachment;

	vkCmdBeginRendering(cmd, &renderingInfo);

	VkViewport viewport{};
	viewport.x = 0.0f;
	viewport.y = 0.0f;
	viewport.width = static_cast<float>(extent.width);
	viewport.height = static_cast<float>(extent.height);
	viewport.minDepth = 0.0f;
	viewport.maxDepth = 1.0f;
	vkCmdSetViewport(cmd, 0, 1, &viewport);

	VkRect2D fullScissor{};
	fullScissor.offset = {0, 0};
	fullScissor.extent = extent;
	vkCmdSetScissor(cmd, 0, 1, &fullScissor);

	const VkBuffer vertexBuffer = sharedByteResources_->nativeQuadBuffer;
	const VkDeviceSize vertexOffset = 0;
	vkCmdBindVertexBuffers(cmd, 0, 1, &vertexBuffer, &vertexOffset);

	uint32_t activeBundle = std::numeric_limits<uint32_t>::max();
	for (const UiRun& run : prepared.runs) {
		if (run.bindingBundleIndex >= prepared.bindings.size())
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
								  FlowUi::ErrorSite::RendererConvertCommands));
		if (activeBundle != run.bindingBundleIndex) {
			const auto& binding = prepared.bindings[run.bindingBundleIndex];
			const VkDescriptorSet sets[]{binding.globalsSet, binding.texturesSet};
			vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, pipelines_.layout, 0u, 2u,
									sets, 0u, nullptr);
			activeBundle = run.bindingBundleIndex;
		}
		FlushRun(cmd, *this, extent, run);
	}

	vkCmdEndRendering(cmd);
}

#if FLOW_UI_DEV_MODE
VkFormat VulkanUiRenderer::devReplayTargetFormat() const noexcept {
	return targetFormat_;
}

VkDescriptorSetLayout VulkanUiRenderer::devReplayGlobalsLayout() const noexcept {
	return descriptors_.set0;
}

void VulkanUiRenderer::recordExternalReplay(VkCommandBuffer commandBuffer, VkExtent2D targetExtent,
											VkDescriptorSet globalsSet,
											std::span<const PreparedUiBinding> replayBindings,
											std::span<const UiRun> replayRuns) const {
	if (commandBuffer == VK_NULL_HANDLE || globalsSet == VK_NULL_HANDLE ||
		targetExtent.width == 0u || targetExtent.height == 0u || replayRuns.empty() ||
		!sharedByteResources_ || pipelines_.layout == VK_NULL_HANDLE) {
		return;
	}

	VkViewport viewport{};
	viewport.width = static_cast<float>(targetExtent.width);
	viewport.height = static_cast<float>(targetExtent.height);
	viewport.minDepth = 0.0f;
	viewport.maxDepth = 1.0f;
	vkCmdSetViewport(commandBuffer, 0u, 1u, &viewport);
	const VkBuffer vertexBuffer = sharedByteResources_->nativeQuadBuffer;
	const VkDeviceSize vertexOffset = 0u;
	vkCmdBindVertexBuffers(commandBuffer, 0u, 1u, &vertexBuffer, &vertexOffset);
	uint32_t activeBundle = std::numeric_limits<uint32_t>::max();
	for (const UiRun& run : replayRuns) {
		if (run.bindingBundleIndex >= replayBindings.size())
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
								  FlowUi::ErrorSite::RendererConvertCommands));
		if (activeBundle != run.bindingBundleIndex) {
			const VkDescriptorSet sets[]{globalsSet,
										 replayBindings[run.bindingBundleIndex].texturesSet};
			vkCmdBindDescriptorSets(commandBuffer, VK_PIPELINE_BIND_POINT_GRAPHICS,
									pipelines_.layout, 0u, 2u, sets, 0u, nullptr);
			activeBundle = run.bindingBundleIndex;
		}
		FlushRun(commandBuffer, *this, targetExtent, run);
	}
}
#endif
