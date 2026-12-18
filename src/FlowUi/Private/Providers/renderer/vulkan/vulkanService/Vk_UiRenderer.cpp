#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererConfigurationValidation.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"
#include "FlowUi/Public/Core/Service/defaults/TextureDefaults.hpp"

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

#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuTiming.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#endif

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void VulkanUiRenderer::appendDevMemorySamples(FlowUi::devSystems::MemorySampleSink& sink,
											  const PreparedUiFrame* prepared) const noexcept {
	try {
		FlowUi::devSystems::DevContainerMemoryAccumulator memory{};
		memory.add(frameResources_);
		memory.add(offscreenFrameResources_);
		memory.add(colorTexturesScratch_);
		memory.add(sampledEntries_);
		for (const auto& entry : sampledEntries_)
			memory.add(entry.stamps);
		FlowUi::devSystems::DevContainerMemoryAccumulator instanceMemory{};
		instanceMemory.add(frameResources_);
		instanceMemory.add(offscreenFrameResources_);
		auto instanceSample = instanceMemory.sample(
			FlowUi::devSystems::memory_sources::kVulkanInstanceDescriptors.id, windowId_);
		instanceSample.flags =
			instanceSample.flags | FlowUi::devSystems::MemorySampleFlag::TuningAggregate;
		(void)sink.append(instanceSample);
		FlowUi::devSystems::DevContainerMemoryAccumulator sampledMemory{};
		sampledMemory.add(sampledEntries_);
		sampledMemory.add(colorTexturesScratch_);
		for (const auto& entry : sampledEntries_)
			sampledMemory.add(entry.stamps);
		auto sampledSample = sampledMemory.sample(
			FlowUi::devSystems::memory_sources::kVulkanSampledDescriptors.id, windowId_);
		sampledSample.flags =
			sampledSample.flags | FlowUi::devSystems::MemorySampleFlag::TuningAggregate;
		(void)sink.append(sampledSample);

		FlowUi::devSystems::appendManagerSample(
			sink, FlowUi::devSystems::memory_sources::kRenderer.id, memory, windowId_);
		if (prepared) {
			// Runs and packet bindings borrow an arena owned by storage.
			(void)sink.append(FlowUi::devSystems::MemoryValueSample{
				.source = FlowUi::devSystems::memory_sources::kVulkanPacketDemand.id,
				.window = windowId_,
				.logicalLiveBytes = static_cast<uint64_t>(prepared->runs.size()) * sizeof(UiRun) +
					static_cast<uint64_t>(prepared->bindings.size()) * sizeof(PreparedUiBinding),
				.objectCount = prepared->runs.size() + prepared->bindings.size(),
				.flags = FlowUi::devSystems::MemorySampleFlag::TuningAggregate,
				.value_fields = uint16_t(FlowUi::devSystems::MemoryValueField::LogicalLive) |
					uint16_t(FlowUi::devSystems::MemoryValueField::Objects),
			});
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

VulkanUiRenderer::BindingCacheCounters VulkanUiRenderer::bindingCacheSnapshot() const noexcept {
	if (bindingCacheCounters_.snapshotSequence != UINT64_MAX)
		++bindingCacheCounters_.snapshotSequence;
	auto snapshot = bindingCacheCounters_;
	if (!bindingTelemetry_)
		return snapshot;
	auto difference = [&](uint64_t total, uint64_t completed) noexcept {
		if (total < completed) {
			snapshot.lifetimeConsistent = false;
			return uint64_t{0u};
		}
		return total - completed;
	};
	for (uint32_t family = 0u; family < 2u; ++family) {
		const auto& counters = (*bindingTelemetry_->families)[family];
		const auto created = counters.poolsCreated.load(std::memory_order_relaxed);
		const auto destroyed = counters.poolsDestroyed.load(std::memory_order_relaxed);
		const auto allocatedSets = counters.setsAllocated.load(std::memory_order_relaxed);
		const auto destroyedSets = counters.setsDestroyed.load(std::memory_order_relaxed);
		const auto retiredPools =
			difference(counters.releasedPools.load(std::memory_order_relaxed),
					   counters.destroyedReleasedPools.load(std::memory_order_relaxed));
		const auto retiredSets =
			difference(counters.releasedSets.load(std::memory_order_relaxed),
					   counters.destroyedReleasedSets.load(std::memory_order_relaxed));
		if (family == 0u) {
			snapshot.globalsPoolsCreated = created;
			snapshot.globalsPoolsDestroyed = destroyed;
			snapshot.globalsSetsAllocated = allocatedSets;
			snapshot.globalsSetsDestroyed = destroyedSets;
			snapshot.globalsPoolsLive = difference(created, destroyed);
			snapshot.globalsSetsLive = difference(allocatedSets, destroyedSets);
			snapshot.globalsPoolsRetired = retiredPools;
			snapshot.globalsSetsRetired = retiredSets;
		} else {
			snapshot.sampledPoolsCreated = created;
			snapshot.sampledPoolsDestroyed = destroyed;
			snapshot.sampledSetsAllocated = allocatedSets;
			snapshot.sampledSetsDestroyed = destroyedSets;
			snapshot.sampledPoolsLive = difference(created, destroyed);
			snapshot.sampledSetsLive = difference(allocatedSets, destroyedSets);
			snapshot.sampledPoolsRetired = retiredPools;
			snapshot.sampledSetsRetired = retiredSets;
		}
	}
	return snapshot;
}

namespace {

std::atomic<uint64_t> nextBindingEncoderIdentity{1u};

[[nodiscard]] uint64_t allocateBindingEncoderIdentity() {
	auto identity = nextBindingEncoderIdentity.load(std::memory_order_relaxed);
	while (identity != UINT64_MAX) {
		if (nextBindingEncoderIdentity.compare_exchange_weak(identity, identity + 1u,
															 std::memory_order_relaxed))
			return identity;
	}
	throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::StorageGenerationExhausted,
													FlowUi::ErrorSite::RendererInitialize));
}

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
	context.observeNativeResult(result, site);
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

static void CreatePipelineObjects(VulkanContext& context, VulkanUiRenderer& renderer) {
	if (renderer.pipelines_.layout == VK_NULL_HANDLE)
		FlowUi::detail::terminateForFatalError(
			FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
							  FlowUi::ErrorSite::RendererPublishPipeline));
	CreatePipelines(context, renderer.pipelines_, renderer.targetFormat_, renderer.resources_);
}

static void BindingCheckpoint(VulkanUiRenderer& renderer,
							  VulkanUiRenderer::BindingFailurePoint point) {
	const bool namedFailure = renderer.bindingFailurePoint_ == point;
	const bool countdownFailure =
		renderer.bindingFailureCountdown_ != 0u && --renderer.bindingFailureCountdown_ == 0u;
	if (namedFailure || countdownFailure) {
		renderer.bindingFailurePoint_ = VulkanUiRenderer::BindingFailurePoint::None;
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::StoragePublicationFailed,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	}
}

static std::vector<VulkanUiRenderer::UiFrameResources>&
ScopeFrameResources(VulkanUiRenderer& renderer, storage::FrameScope scope) {
	if (scope == storage::FrameScope::WindowFrame)
		return renderer.frameResources_;
	if (scope == storage::FrameScope::OffscreenJob)
		return renderer.offscreenFrameResources_;
	throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::FramePhaseViolation,
													FlowUi::ErrorSite::RendererPublishDescriptors));
}

template <typename Group>
static void ReleaseCachedGroup(storage::ActiveStorageSystem& storageSystem,
							   storage::NativeObjectGroupHandle<Group> handle,
							   storage::SubmissionSerial lastUse = 0u) {
	const auto* native = storageSystem.nativeGroup(handle);
	const bool alreadyReleased = native && native->cacheReleased;
	if (native)
		native->markCacheReleased();
	try {
		storageSystem.releaseNativeGroup(handle, lastUse);
	} catch (...) {
		if (native && !alreadyReleased)
			native->setCacheReleased(false);
		throw;
	}
}

static void ReleaseSampledEndpoint(storage::ActiveStorageSystem& storageSystem,
								   const VulkanUiRenderer::SampledCacheEntry& entry,
								   storage::SubmissionSerial lastUse = 0u) {
	const auto* native = storageSystem.nativeGroup(entry.group);
	const bool alreadyReleased = native && native->cacheReleased;
	if (native)
		native->markCacheReleased();
	try {
		storageSystem.releaseRendererBinding(entry.endpoint, lastUse);
	} catch (...) {
		if (native && !alreadyReleased)
			native->setCacheReleased(false);
		throw;
	}
}

/** Globals own only their exact slot buffer, independently of all sampled generations. */
static void EnsureGlobalsGeneration(VulkanContext& context, VulkanUiRenderer& renderer,
									VulkanUiRenderer::UiFrameResources& slot,
									storage::FrameScope scope = storage::FrameScope::WindowFrame) {
	auto& storageSystem = *renderer.storage_;
	const auto scopeIndex = scope == storage::FrameScope::OffscreenJob ? 1u : 0u;
	if (slot.globalsGroup) {
		++renderer.bindingCacheCounters_.globalsHits;
		++renderer.bindingCacheCounters_.globalsHitsByScope[scopeIndex];
		return;
	}
	++renderer.bindingCacheCounters_.globalsMisses;
	++renderer.bindingCacheCounters_.globalsMissesByScope[scopeIndex];
	FlowUi::detail::renderer::VulkanInstanceBindingGroup candidate;
	candidate.telemetry = renderer.bindingTelemetry_;
	candidate.device = context.device;
	candidate.domainIdentity = storageSystem.graphicsDomainIdentity();
	candidate.deviceEpoch = storageSystem.graphicsDeviceEpoch();
	const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1u};
	VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
	pool.maxSets = 1u;
	pool.poolSizeCount = 1u;
	pool.pPoolSizes = &size;
	BindingCheckpoint(renderer, VulkanUiRenderer::BindingFailurePoint::BeforePool);
	vkCheck(vkCreateDescriptorPool(context.device, &pool, nullptr, &candidate.descriptorPool),
			FlowUi::ErrorSite::RendererPublishDescriptors, context);
	++renderer.bindingCacheCounters_.globalsPoolsCreated;
	(*candidate.telemetry->families)[0].poolsCreated.fetch_add(1u, std::memory_order_relaxed);
	VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
	allocate.descriptorPool = candidate.descriptorPool;
	allocate.descriptorSetCount = 1u;
	allocate.pSetLayouts = &renderer.descriptors_.set0;
	vkCheck(vkAllocateDescriptorSets(context.device, &allocate, &candidate.descriptorSet),
			FlowUi::ErrorSite::RendererPublishDescriptors, context);
	++renderer.bindingCacheCounters_.globalsSetsAllocated;
	candidate.allocatedSetCount = 1u;
	(*candidate.telemetry->families)[0].setsAllocated.fetch_add(1u, std::memory_order_relaxed);
	const VkDescriptorBufferInfo buffer{
		NativeHandleFromBits<VkBuffer>(slot.nativeBuffer.nativeBuffer), 0u, slot.capacityBytes};
	VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
	write.dstSet = candidate.descriptorSet;
	write.dstBinding = 0u;
	write.descriptorCount = 1u;
	write.descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
	write.pBufferInfo = &buffer;
	vkUpdateDescriptorSets(context.device, 1u, &write, 0u, nullptr);
	++renderer.bindingCacheCounters_.descriptorWrites;
	const std::array uses{storage::useOf(renderer.layoutHandle_),
						  storage::useOf(slot.instanceBuffer),
						  storage::useOf(renderer.bindingTelemetryHandle_)};
	BindingCheckpoint(renderer, VulkanUiRenderer::BindingFailurePoint::BeforeAdoption);
	const auto adopted = storageSystem.adoptNativeGroup(
		std::move(candidate), uses, renderer.windowId_,
		storageSystem.intern("FlowUi instance descriptor generation"));
	if (!adopted)
		throw FlowUi::FlowUiException(adopted.error());
	slot.globalsGroup = *adopted;
	slot.globalsSet = storageSystem.nativeGroup(*adopted)->descriptorSet;
}

/** Cache one immutable atlas selection, with separate mutable color tables per admitted slot. */
static VulkanUiRenderer::SampledCacheEntry&
SelectSampledGeneration(VulkanContext& context, VulkanUiRenderer& renderer,
						storage::FrameScope scope, storage::FrameEpoch epoch,
						storage::ImageViewHandle atlasView, storage::SamplerHandle atlasSampler,
						bool primary = false) {
	auto& storageSystem = *renderer.storage_;
	const auto scopeIndex = scope == storage::FrameScope::OffscreenJob ? 1u : 0u;
	if (renderer.cacheUseSequence_ == UINT64_MAX)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::StorageGenerationExhausted,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	const uint64_t useSequence = ++renderer.cacheUseSequence_;
	for (auto& entry : renderer.sampledEntries_) {
		if (entry.endpoint && !entry.poisoned && entry.scope == scope &&
			entry.atlasView == atlasView && entry.atlasSampler == atlasSampler &&
			storageSystem.nativeGroup(entry.group)) {
			entry.lastUse = useSequence;
			entry.selectedEpoch = epoch;
			++renderer.bindingCacheCounters_.sampledHits;
			++renderer.bindingCacheCounters_.sampledHitsByScope[scopeIndex];
			return entry;
		}
	}
	++renderer.bindingCacheCounters_.sampledMisses;
	++renderer.bindingCacheCounters_.sampledMissesByScope[scopeIndex];
	bool sameView = false, sameScope = false, sameNativeOtherScope = false, poisonedMatch = false;
	for (const auto& previous : renderer.sampledEntries_) {
		sameScope |= previous.scope == scope;
		sameView |= previous.scope == scope && previous.atlasView == atlasView;
		const bool sameNative =
			previous.atlasView == atlasView && previous.atlasSampler == atlasSampler;
		sameNativeOtherScope |= sameNative && previous.scope != scope;
		poisonedMatch |= sameNative && previous.scope == scope && previous.poisoned;
	}
	if (poisonedMatch)
		++renderer.bindingCacheCounters_.sampledPoisonMisses;
	else if (sameNativeOtherScope)
		++renderer.bindingCacheCounters_.sampledScopeMisses;
	else if (sameView)
		++renderer.bindingCacheCounters_.sampledSamplerMisses;
	else if (sameScope)
		++renderer.bindingCacheCounters_.sampledViewMisses;
	else
		++renderer.bindingCacheCounters_.sampledColdMisses;
	size_t destination = renderer.sampledEntries_.size();
	if (destination >= renderer.maxSampledEntries_) {
		uint64_t oldest = UINT64_MAX;
		for (size_t entryIndex = 0u; entryIndex < renderer.sampledEntries_.size(); ++entryIndex) {
			const auto& entry = renderer.sampledEntries_[entryIndex];
			if ((!entry.primary || entry.poisoned) && entry.selectedEpoch != epoch &&
				entry.lastUse < oldest) {
				oldest = entry.lastUse;
				destination = entryIndex;
			}
		}
		if (destination == renderer.sampledEntries_.size()) {
			++renderer.bindingCacheCounters_.capacityRejections;
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
								  FlowUi::ErrorSite::RendererPublishDescriptors));
		}
	}
	if (renderer.sampledEntries_.size() == renderer.sampledEntries_.capacity() &&
		destination == renderer.sampledEntries_.size())
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	VulkanUiRenderer::SampledCacheEntry entry;
	entry.stamps.resize(static_cast<size_t>(renderer.frameResourceCount_) *
						renderer.maxUiImageDescriptors_);
	entry.atlasView = atlasView;
	entry.atlasSampler = atlasSampler;
	entry.scope = scope;
	entry.primary = primary;
	entry.lastUse = useSequence;
	entry.selectedEpoch = epoch;
	FlowUi::detail::renderer::VulkanSampledBindingGroup candidate;
	candidate.telemetry = renderer.bindingTelemetry_;
	candidate.device = context.device;
	candidate.domainIdentity = storageSystem.graphicsDomainIdentity();
	candidate.deviceEpoch = storageSystem.graphicsDeviceEpoch();
	candidate.textureSets.resize(renderer.frameResourceCount_);
	const VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
									renderer.frameResourceCount_ *
										(1u + renderer.maxUiImageDescriptors_)};
	VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
	pool.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
	pool.maxSets = renderer.frameResourceCount_;
	pool.poolSizeCount = 1u;
	pool.pPoolSizes = &size;
	BindingCheckpoint(renderer, VulkanUiRenderer::BindingFailurePoint::BeforePool);
	vkCheck(vkCreateDescriptorPool(context.device, &pool, nullptr, &candidate.descriptorPool),
			FlowUi::ErrorSite::RendererPublishDescriptors, context);
	++renderer.bindingCacheCounters_.sampledPoolsCreated;
	(*candidate.telemetry->families)[1].poolsCreated.fetch_add(1u, std::memory_order_relaxed);
	std::array<VkDescriptorSetLayout, FlowUi::maximumRendererFramesInFlight> layouts{};
	std::fill_n(layouts.begin(), renderer.frameResourceCount_, renderer.descriptors_.set1);
	VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
	allocate.descriptorPool = candidate.descriptorPool;
	allocate.descriptorSetCount = renderer.frameResourceCount_;
	allocate.pSetLayouts = layouts.data();
	vkCheck(vkAllocateDescriptorSets(context.device, &allocate, candidate.textureSets.data()),
			FlowUi::ErrorSite::RendererPublishDescriptors, context);
	renderer.bindingCacheCounters_.sampledSetsAllocated += renderer.frameResourceCount_;
	candidate.allocatedSetCount = renderer.frameResourceCount_;
	(*candidate.telemetry->families)[1].setsAllocated.fetch_add(renderer.frameResourceCount_,
																std::memory_order_relaxed);
	const VkDescriptorImageInfo atlas{storageSystem.nativeSampler(atlasSampler).nativeSampler,
									  storageSystem.nativeImageView(atlasView).nativeImageView,
									  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
	if (!atlas.sampler || !atlas.imageView)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	for (const auto textureSet : candidate.textureSets) {
		VkWriteDescriptorSet write{VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
		write.dstSet = textureSet;
		write.dstBinding = 0u;
		write.descriptorCount = 1u;
		write.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		write.pImageInfo = &atlas;
		vkUpdateDescriptorSets(context.device, 1u, &write, 0u, nullptr);
		++renderer.bindingCacheCounters_.descriptorWrites;
	}
	const std::array dependencies{storage::useOf(renderer.layoutHandle_), storage::useOf(atlasView),
								  storage::useOf(atlasSampler),
								  storage::useOf(renderer.bindingTelemetryHandle_)};
	BindingCheckpoint(renderer, VulkanUiRenderer::BindingFailurePoint::BeforeAdoption);
	const auto adopted = storageSystem.adoptNativeGroup(
		std::move(candidate), dependencies, renderer.windowId_,
		storageSystem.intern("FlowUi sampled descriptor generation"));
	if (!adopted)
		throw FlowUi::FlowUiException(adopted.error());
	entry.group = *adopted;
	const FlowUi::detail::renderer::VulkanSampledBindingGroup* previousPrimary = nullptr;
	bool previousWasReleased = false;
	bool activated = false;
	try {
		BindingCheckpoint(renderer, VulkanUiRenderer::BindingFailurePoint::BeforeEndpoint);
		if (primary && scope == storage::FrameScope::WindowFrame && !renderer.offscreenTarget_) {
			previousPrimary = storageSystem.nativeGroup(renderer.bindingGroupHandle_);
			if (previousPrimary) {
				previousWasReleased = previousPrimary->cacheReleased;
				previousPrimary->markCacheReleased();
			}
		}
		entry.endpoint = storageSystem.createRendererBinding(
			{.window = renderer.windowId_,
			 .owner = storage::useOf(entry.group),
			 .framesInFlight = renderer.frameResourceCount_,
			 .bindingCapacity = renderer.maxUiImageDescriptors_,
			 .activateForWindow = primary && scope == storage::FrameScope::WindowFrame &&
								  !renderer.offscreenTarget_});
		activated = true;
		// Window activation transfers the previous creator reference automatically.
		if (primary && scope == storage::FrameScope::WindowFrame && !renderer.offscreenTarget_) {
			for (auto& previous : renderer.sampledEntries_)
				if (previous.endpoint == renderer.descriptorBundleHandle_)
					previous.endpoint = {};
			renderer.descriptorBundleHandle_ = {};
			renderer.bindingGroupHandle_ = {};
			renderer.nativeDescriptors_ = nullptr;
		}
		storageSystem.releaseNativeGroup(entry.group);
	} catch (...) {
		if (previousPrimary && !activated && !previousWasReleased)
			previousPrimary->setCacheReleased(false);
		storageSystem.releaseNativeGroup(entry.group);
		throw;
	}
	try {
		if (destination < renderer.sampledEntries_.size()) {
			if (renderer.sampledEntries_[destination].endpoint) {
				ReleaseSampledEndpoint(storageSystem, renderer.sampledEntries_[destination]);
			}
			renderer.sampledEntries_[destination] = std::move(entry);
			++renderer.bindingCacheCounters_.cacheEvictions;
		} else {
			renderer.sampledEntries_.emplace_back(std::move(entry));
		}
	} catch (...) {
		ReleaseSampledEndpoint(storageSystem, entry);
		throw;
	}
	auto& published = renderer.sampledEntries_[destination];
	if (primary && scope == storage::FrameScope::WindowFrame) {
		renderer.descriptorBundleHandle_ = published.endpoint;
		renderer.bindingGroupHandle_ = published.group;
		renderer.nativeDescriptors_ = storageSystem.nativeGroup(published.group);
	}
	return published;
}

static void WriteColorDescriptors(VulkanUiRenderer& renderer, VkDevice device,
								  VkDescriptorSet target,
								  std::span<const storage::DescriptorWriteRecord> records) {
	if (!target || records.size() > kDefaultMaxUiImageDescriptors)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	std::array<VkDescriptorImageInfo, kDefaultMaxUiImageDescriptors> infos{};
	std::array<VkWriteDescriptorSet, kDefaultMaxUiImageDescriptors> writes{};
	for (size_t recordIndex = 0u; recordIndex < records.size(); ++recordIndex) {
		const auto& record = records[recordIndex];
		if (record.descriptorIndex >= renderer.maxUiImageDescriptors_ || !record.nativeImageView ||
			!record.nativeSampler)
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererNativeResourceInvalid,
								  FlowUi::ErrorSite::RendererPublishDescriptors));
		infos[recordIndex] = {NativeHandleFromBits<VkSampler>(record.nativeSampler),
							  NativeHandleFromBits<VkImageView>(record.nativeImageView),
							  VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
		writes[recordIndex] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
		writes[recordIndex].dstSet = target;
		writes[recordIndex].dstBinding = 1u;
		writes[recordIndex].dstArrayElement = record.descriptorIndex;
		writes[recordIndex].descriptorCount = 1u;
		writes[recordIndex].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[recordIndex].pImageInfo = &infos[recordIndex];
	}
	if (!records.empty()) {
		vkUpdateDescriptorSets(device, static_cast<uint32_t>(records.size()), writes.data(), 0u,
							   nullptr);
		renderer.bindingCacheCounters_.descriptorWrites += records.size();
	}
}

static storage::PreparedTextureBindings
PrepareSampledBindings(VulkanContext& context, VulkanUiRenderer& renderer,
					   const storage::FrameToken& frame, VulkanUiRenderer::SampledCacheEntry& entry,
					   std::span<const storage::TextureHandle> textures) {
	auto& storageSystem = *renderer.storage_;
	const auto prepared = storageSystem.prepareTextureBindings(frame, textures, entry.endpoint);
	if (prepared.requiredDescriptorCapacity > renderer.maxUiImageDescriptors_ ||
		prepared.dirtyBindings.size() > renderer.maxUiImageDescriptors_)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	const auto* native = storageSystem.nativeGroup(entry.group);
	if (!native || frame.frameSlot >= native->textureSets.size())
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	std::array<storage::DescriptorWriteRecord, kDefaultMaxUiImageDescriptors> changed{};
	size_t changedCount = 0u;
	const size_t offset = static_cast<size_t>(frame.frameSlot) * renderer.maxUiImageDescriptors_;
	for (const auto& record : prepared.dirtyBindings) {
		if (record.descriptorIndex >= renderer.maxUiImageDescriptors_)
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
								  FlowUi::ErrorSite::RendererPublishDescriptors));
		const auto& stamp = entry.stamps[offset + record.descriptorIndex];
		if (stamp.acknowledged && stamp.view == record.nativeImageView &&
			stamp.sampler == record.nativeSampler)
			++renderer.bindingCacheCounters_.descriptorWritesAvoided;
		else
			changed[changedCount++] = record;
	}
	try {
		WriteColorDescriptors(renderer, context.device, native->textureSets[frame.frameSlot],
							  std::span(changed).first(changedCount));
		BindingCheckpoint(renderer, VulkanUiRenderer::BindingFailurePoint::BeforeAcknowledgement);
		storageSystem.acknowledgeTextureBindings(frame, prepared.dirtyBindings, entry.endpoint);
		renderer.bindingCacheCounters_.descriptorAcknowledgements += prepared.dirtyBindings.size();
		for (const auto& record : prepared.dirtyBindings)
			entry.stamps[offset + record.descriptorIndex] = {record.nativeImageView,
															 record.nativeSampler, true};
	} catch (...) {
		entry.poisoned = true;
		++renderer.bindingCacheCounters_.poisonedEntries;
		throw;
	}
	return prepared;
}

static void
EnsureInstanceBufferCapacity(VulkanUiRenderer& renderer, uint32_t frameSlot, uint64_t requiredBytes,
							 storage::FrameScope scope = storage::FrameScope::WindowFrame) {
	if (requiredBytes == 0)
		return;
	if (!renderer.storage_ || renderer.windowId_ == FlowUi::InvalidWindowId) {
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
							  FlowUi::ErrorSite::RendererPublishDescriptors));
	}
	auto& scopeResources = ScopeFrameResources(renderer, scope);
	if (frameSlot >= scopeResources.size()) {
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::FramePhaseViolation, FlowUi::ErrorSite::RendererPublishDescriptors));
	}

	VulkanUiRenderer::UiFrameResources& slot = scopeResources[frameSlot];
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
		if (slot.globalsGroup) {
			ReleaseCachedGroup(*renderer.storage_, slot.globalsGroup);
			slot.globalsGroup = {};
			slot.globalsSet = VK_NULL_HANDLE;
		}
		slot.instanceBuffer = replacement;
		if (oldHandle)
			++renderer.bindingCacheCounters_.globalsBufferChanges;
		slot.nativeBuffer = replacementNative;
		slot.capacityBytes = newSize;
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
						const PreparedPacketResource& preparedResource,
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
			if (primitive.explicitCoverage) {
				// Images use the border lanes to deliver their independent destination mask.
				std::memcpy(nativeBytes.data() + offsetof(UiInstance, borderL),
							&primitive.imageMaskBounds, sizeof(primitive.imageMaskBounds));
			}
			textureIndex = preparedResource.colorDescriptorIndex;
		} else
			encoded.solidMode = static_cast<uint32_t>(primitive.border);
		if (primitive.explicitCoverage)
			encoded.solidMode |= 32u;
		encoded.texIndex = textureIndex;
	}
}

[[nodiscard]] bool equalClip(const RectF& left,
							 const FlowUi::detail::render::RenderRect& right) noexcept {
	return left.x == right.x && left.y == right.y && left.w == right.width &&
		   left.h == right.height;
}

/** Read a packet-local mapping with a release-build safety guard. */
[[nodiscard]] FlowUi::Result<PreparedPacketResource>
preparedResourceForPrimitive(const FlowUi::detail::render::RenderPrimitive& primitive,
							 std::span<const PreparedPacketResource> resources) noexcept {
	if (primitive.kind == FlowUi::detail::render::PrimitiveKind::Shape)
		return PreparedPacketResource{};
	if (primitive.resourceIndex >= resources.size())
		return FlowUi::unexpectedError(FlowUi::makeError(
			FlowUi::ErrorCode::RenderCommandInvalid, FlowUi::ErrorSite::RendererConvertCommands));
	return resources[primitive.resourceIndex];
}

[[nodiscard]] FlowUi::Result<uint32_t>
packValidatedUiPacket(const FlowUi::detail::render::RenderPacket& packet,
					  std::span<const PreparedPacketResource> resources,
					  std::span<UiInstance> instances, std::span<UiRun> runs) noexcept {
	namespace render = FlowUi::detail::render;
	if (resources.size() != packet.resources.size() || instances.size() < packet.primitives.size())
		return FlowUi::unexpectedError(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererConvertCommands));
	uint32_t runCount = 0u;
	for (const auto& interval : packet.clipIntervals) {
		if (interval.firstPrimitive > packet.primitives.size() ||
			interval.primitiveCount > packet.primitives.size() - interval.firstPrimitive)
			return FlowUi::unexpectedError(
				FlowUi::makeError(FlowUi::ErrorCode::RenderCommandInvalid,
								  FlowUi::ErrorSite::RendererConvertCommands));
		for (uint32_t offset = 0u; offset < interval.primitiveCount; ++offset) {
			const uint32_t primitiveIndex = interval.firstPrimitive + offset;
			const auto& primitive = packet.primitives[primitiveIndex];
			const auto resolved = preparedResourceForPrimitive(primitive, resources);
			if (!resolved)
				return FlowUi::unexpectedError(resolved.error());
			const auto source = packet.primitives.subspan(primitiveIndex, 1u);
			const auto destination = instances.subspan(primitiveIndex, 1u);
			switch (primitive.kind) {
			case render::PrimitiveKind::Shape:
				packPrimitiveRange<render::PrimitiveKind::Shape>(source, *resolved, destination);
				break;
			case render::PrimitiveKind::Glyph:
				packPrimitiveRange<render::PrimitiveKind::Glyph>(source, *resolved, destination);
				break;
			case render::PrimitiveKind::Image:
				packPrimitiveRange<render::PrimitiveKind::Image>(source, *resolved, destination);
				break;
			default:
				return FlowUi::unexpectedError(
					FlowUi::makeError(FlowUi::ErrorCode::RenderCommandInvalid,
									  FlowUi::ErrorSite::RendererConvertCommands));
			}
			const auto type = nativeUiType(primitive.kind);
			const auto bundle = resolved->atlasBindingBundleIndex;
			if (runCount == 0u || runs[runCount - 1u].type != type ||
				runs[runCount - 1u].bindingBundleIndex != bundle ||
				!equalClip(runs[runCount - 1u].scissor, interval.clip)) {
				if (runCount >= runs.size())
					return FlowUi::unexpectedError(
						FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
										  FlowUi::ErrorSite::RendererConvertCommands));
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
		offscreenFrameResources_.assign(frameResourceCount_, UiFrameResources{});
		sampledEntries_.reserve(maxSampledEntries_);
		colorTexturesScratch_.reserve(maxUiImageDescriptors_);
		if (cacheGeneration_ == UINT64_MAX)
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::StorageGenerationExhausted,
								  FlowUi::ErrorSite::RendererInitialize));
		bindingCacheCounters_ = {};
		bindingCacheCounters_.graphicsDomainIdentity = storageSystem.graphicsDomainIdentity();
		bindingCacheCounters_.deviceEpoch = storageSystem.graphicsDeviceEpoch();
		bindingCacheCounters_.producerGeneration = ++cacheGeneration_;
		bindingCacheCounters_.encoderIdentity = allocateBindingEncoderIdentity();
		bindingCacheCounters_.window = windowId_;
		bindingResourcesDirty_ = true;
		FlowUi::detail::renderer::VulkanBindingTelemetryGroup telemetry;
		telemetry.families = std::make_unique<
			std::array<FlowUi::detail::renderer::VulkanDescriptorLifetimeCounters, 2>>();
		telemetry.domainIdentity = storageSystem.graphicsDomainIdentity();
		telemetry.deviceEpoch = storageSystem.graphicsDeviceEpoch();
		const auto adoptedTelemetry = storageSystem.adoptNativeGroup(
			std::move(telemetry), {}, windowId_,
			storageSystem.intern("FlowUi descriptor lifetime telemetry"));
		if (!adoptedTelemetry)
			throw FlowUi::FlowUiException(adoptedTelemetry.error());
		bindingTelemetryHandle_ = *adoptedTelemetry;
		bindingTelemetry_ = storageSystem.nativeGroup(bindingTelemetryHandle_);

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

		for (auto& slot : frameResources_)
			EnsureGlobalsGeneration(vk, *this, slot);
		SelectSampledGeneration(vk, *this, storage::FrameScope::WindowFrame, 0u,
								sharedResources.placeholderFontView, sharedResources.linearSampler,
								true);
		bindingResourcesDirty_ = false;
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
	bindingResourcesDirty_ = true;
	frameResourceCount_ = 1u;

	if (storage_ &&
		(&storageSystem != storage_ || (nativeLayout_ && nativeLayout_->device != vk.device)))
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
														FlowUi::ErrorSite::RendererInitialize));
	for (auto& entry : sampledEntries_) {
		if (entry.endpoint) {
			ReleaseSampledEndpoint(storageSystem, entry, lastUse);
		}
	}
	sampledEntries_.clear();
	descriptorBundleHandle_ = {};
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

	for (auto* scopeResources : {&frameResources_, &offscreenFrameResources_}) {
		for (auto& slot : *scopeResources) {
			if (slot.globalsGroup) {
				ReleaseCachedGroup(storageSystem, slot.globalsGroup, lastUse);
			}
			if (slot.instanceBuffer)
				storageSystem.releaseBuffer(slot.instanceBuffer, lastUse);
		}
		scopeResources->clear();
	}
	if (bindingTelemetryHandle_) {
		bindingCacheCounters_ = bindingCacheSnapshot();
		storageSystem.releaseNativeGroup(bindingTelemetryHandle_, lastUse);
		bindingTelemetryHandle_ = {};
		bindingTelemetry_ = nullptr;
	}
	colorTexturesScratch_.clear();
	cacheUseSequence_ = 0u;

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
	if (frameSlot >= frameResourceCount_ || prepared.epoch == 0u ||
		prepared.requiredDescriptorCapacity > maxUiImageDescriptors_)
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::FramePhaseViolation, FlowUi::ErrorSite::RendererPublishDescriptors));
	if (!targetSet) {
		if (!nativeDescriptors_ || frameSlot >= nativeDescriptors_->textureSets.size())
			throw FlowUi::FlowUiException(
				FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
								  FlowUi::ErrorSite::RendererPublishDescriptors));
		targetSet = nativeDescriptors_->textureSets[frameSlot];
	}
	// External adapters acknowledge separately: invalidate residency before changing their sink.
	for (auto& entry : sampledEntries_) {
		const auto* native = storage_->nativeGroup(entry.group);
		if (native && native->textureSets[frameSlot] == targetSet) {
			const size_t offset = static_cast<size_t>(frameSlot) * maxUiImageDescriptors_;
			for (size_t descriptorIndex = 0u; descriptorIndex < maxUiImageDescriptors_;
				 ++descriptorIndex)
				entry.stamps[offset + descriptorIndex].acknowledged = false;
		}
	}
	WriteColorDescriptors(*this, device, targetSet, prepared.dirtyBindings);
}

PreparedUiFrame
VulkanUiRenderer::prepareFrame(VulkanContext& context, storage::ActiveStorageSystem& storageSystem,
							   const storage::FrameToken& frame,
							   const FlowUi::detail::render::PacketTarget& expectedTarget,
							   FlowUi::detail::render::RenderInput input
#if FLOWUI_CONFIG_DEV_MODE
							   ,
							   FlowUi::devSystems::DevTimingRecorder* timingRecorder
#endif
) {
	namespace render = FlowUi::detail::render;
#if FLOWUI_CONFIG_DEV_MODE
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
		frameSlot >= frameResourceCount_ ||
		(frame.scope != storage::FrameScope::WindowFrame &&
		 frame.scope != storage::FrameScope::OffscreenJob) ||
		expectedTarget.extent.width > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()) ||
		expectedTarget.extent.height > static_cast<uint32_t>(std::numeric_limits<int32_t>::max()))
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
							  FlowUi::ErrorSite::RendererConvertCommands));

	// Admit the active mutable storage epoch before native allocations or descriptor writes.
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
	FlowUi::devSystems::ManualTimingZone preparePhase{};
	const auto beginPhase = [&](const FlowUi::devSystems::TimingZoneDescriptor& descriptor) noexcept {
		preparePhase.end();
		if (timingRecorder)
			preparePhase.begin(*timingRecorder, descriptor);
	};
	beginPhase(FlowUi::devSystems::makeTimingDescriptor(
		FlowUi::devSystems::TimingCategory::RendererCpu, FlowUi::devSystems::TimingZoneRole::Work,
		"flowui.renderer.measure_packet_capacity", FlowUi::devSystems::TimingSourceLocation::current(),
		FlowUi::devSystems::CpuTimingLevel::Balanced));
#endif
	auto arena = storageSystem.frameArena(frame, storage::MemoryClass::FrameTransient);
	struct ResourceTable {
		std::span<const render::PacketResource> resources{};
		std::span<PreparedPacketResource> prepared{};
	};
	auto tables = arena.allocateArray<ResourceTable>(input.layers.size());
	auto layerTables = arena.allocateArray<size_t>(input.layers.size());
	if (tables.size() != input.layers.size() || layerTables.size() != input.layers.size())
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererConvertCommands));
	size_t tableCount = 0u;
	size_t instanceCapacity = 0u;
	size_t resourceCapacity = 0u;
	for (size_t layerIndex = 0u; layerIndex < input.layers.size(); ++layerIndex) {
		const auto& packet = input.layers[layerIndex].view();
		if (const auto valid = render::validatePacketTarget(packet, expectedTarget); !valid)
			throw FlowUi::FlowUiException(valid.error());
		instanceCapacity = CheckedSizeAdd(instanceCapacity, packet.primitives.size());
		size_t tableIndex = 0u;
		while (tableIndex < tableCount &&
			   (tables[tableIndex].resources.data() != packet.resources.data() ||
				tables[tableIndex].resources.size() != packet.resources.size()))
			++tableIndex;
		if (tableIndex == tableCount) {
			tables[tableCount++] = {.resources = packet.resources};
			resourceCapacity = CheckedSizeAdd(resourceCapacity, packet.resources.size());
		} else {
			++bindingCacheCounters_.sharedResourceTableReuses;
		}
		layerTables[layerIndex] = tableIndex;
	}
	if (instanceCapacity > std::numeric_limits<uint32_t>::max() ||
		resourceCapacity >= std::numeric_limits<uint32_t>::max() ||
		instanceCapacity > std::numeric_limits<uint64_t>::max() / sizeof(UiInstance))
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererConvertCommands));
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
	preparePhase.end();
#endif
	if (instanceCapacity == 0u)
		return {.epoch = frame.epoch, .originatingFrameSlot = frameSlot, .originatingScope = frame.scope};

	auto& slot = ScopeFrameResources(*this, frame.scope)[frameSlot];
	if (slot.preparedEpoch == frame.epoch) {
		++bindingCacheCounters_.unsafeReuseRejections;
		throw FlowUi::FlowUiException(FlowUi::makeError(
			FlowUi::ErrorCode::FramePhaseViolation, FlowUi::ErrorSite::RendererConvertCommands));
	}
	bindingCacheCounters_.lastScope = frame.scope;
	bindingCacheCounters_.lastFrameSlot = frameSlot;
	bindingCacheCounters_.lastFrameEpoch = frame.epoch;
	const uint64_t requiredBytes = static_cast<uint64_t>(instanceCapacity) * sizeof(UiInstance);
	{
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder, FlowUi::devSystems::TimingCategory::RendererCpu,
			FlowUi::devSystems::TimingZoneRole::Work, "flowui.renderer.ensure_instance_buffer");
#endif
		EnsureInstanceBufferCapacity(*this, frameSlot, requiredBytes, frame.scope);
		EnsureGlobalsGeneration(context, *this, slot, frame.scope);
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
	beginPhase(FlowUi::devSystems::makeTimingDescriptor(
		FlowUi::devSystems::TimingCategory::RendererCpu, FlowUi::devSystems::TimingZoneRole::Work,
		"flowui.renderer.prepare_packet_bindings", FlowUi::devSystems::TimingSourceLocation::current(),
		FlowUi::devSystems::CpuTimingLevel::Balanced));
#endif
	auto& primary = SelectSampledGeneration(context, *this, frame.scope, frame.epoch,
											sharedByteResources_->placeholderFontView,
											sharedByteResources_->linearSampler, true);
	bindingResourcesDirty_ = false;
	auto& colorTextures = colorTexturesScratch_;
	colorTextures.clear();
	colorTextures.reserve(resourceCapacity);
	for (const auto& table : tables.first(tableCount))
		for (const auto& resource : table.resources)
			if (resource.role == render::PacketResourceRole::ColorTexture)
				colorTextures.emplace_back(resource.texture);

	auto bindings = arena.allocateArray<PreparedUiBinding>(CheckedSizeAdd(resourceCapacity, 1u));
	auto preparedResources = arena.allocateArray<PreparedPacketResource>(resourceCapacity);
	auto runs = arena.allocateArray<UiRun>(instanceCapacity);
	if (bindings.size() != resourceCapacity + 1u || preparedResources.size() != resourceCapacity ||
		runs.size() != instanceCapacity)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererCapacityExceeded,
							  FlowUi::ErrorSite::RendererConvertCommands));
	const auto* primaryNative = storageSystem.nativeGroup(primary.group);
	bindings[0] = {slot.globalsSet, primaryNative->textureSets[frameSlot], primary.endpoint};
	const auto colorBindings =
		PrepareSampledBindings(context, *this, frame, primary, colorTextures);
	const std::array rendererUses{
		storage::useOf(layoutHandle_), storage::useOf(pipelineBundleHandle_),
		storage::useOf(slot.globalsGroup), storage::useOf(primary.endpoint),
		storage::useOf(sharedByteResources_->quadBuffer)};
	storageSystem.trackUses(frame, rendererUses);

	uint32_t bindingCount = 1u;
	size_t resourceOffset = 0u;
	for (auto& table : tables.first(tableCount)) {
		++bindingCacheCounters_.resourceTablesResolved;
		table.prepared = preparedResources.subspan(resourceOffset, table.resources.size());
		resourceOffset += table.resources.size();
		for (size_t resourceIndex = 0u; resourceIndex < table.resources.size(); ++resourceIndex) {
			++bindingCacheCounters_.resourceDeclarationsResolved;
			const auto& resource = table.resources[resourceIndex];
			auto& prepared = table.prepared[resourceIndex];
			prepared = {};
			if (resource.role == render::PacketResourceRole::ColorTexture) {
				const auto texture = resource.texture;
				if (texture && texture.index < colorBindings.bindingsByTextureIndex.size()) {
					const auto& binding = colorBindings.bindingsByTextureIndex[texture.index];
					if (binding.textureGeneration == texture.generation)
						prepared.colorDescriptorIndex = binding.descriptorIndex;
				}
			}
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
			auto& entry = SelectSampledGeneration(context, *this, frame.scope, frame.epoch,
												  source->imageView, source->sampler);
			uint32_t existingBinding = 0u;
			while (existingBinding < bindingCount &&
				   bindings[existingBinding].registration != entry.endpoint)
				++existingBinding;
			prepared.atlasBindingBundleIndex = existingBinding;
			if (existingBinding == bindingCount) {
				PrepareSampledBindings(context, *this, frame, entry, colorTextures);
				const auto* native = storageSystem.nativeGroup(entry.group);
				bindings[bindingCount++] = {slot.globalsSet, native->textureSets[frameSlot],
											entry.endpoint};
				const std::array uses{storage::useOf(entry.endpoint)};
				storageSystem.trackUses(frame, uses);
			}
		}
	}

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
	beginPhase(FlowUi::devSystems::makeTimingDescriptor(
		FlowUi::devSystems::TimingCategory::RendererCpu, FlowUi::devSystems::TimingZoneRole::Work,
		"flowui.renderer.pack_packet_instances", FlowUi::devSystems::TimingSourceLocation::current(),
		FlowUi::devSystems::CpuTimingLevel::Balanced));
#endif
	const auto write = storageSystem.beginBufferWrite(frame, slot.instanceBuffer, 0u, requiredBytes,
													  storage::BufferWriteMode::DirectMapped);
	std::span<UiInstance> instances{reinterpret_cast<UiInstance*>(write.data), instanceCapacity};
	uint32_t instanceCount = 0u;
	uint32_t runCount = 0u;
	for (size_t layerIndex = 0u; layerIndex < input.layers.size(); ++layerIndex) {
		const auto& packet = input.layers[layerIndex].view();
		const auto layerRunCount =
			packValidatedUiPacket(packet, tables[layerTables[layerIndex]].prepared,
								  instances.subspan(instanceCount), runs.subspan(runCount));
		if (!layerRunCount)
			throw FlowUi::FlowUiException(layerRunCount.error());
		for (uint32_t runOffset = 0u; runOffset < *layerRunCount; ++runOffset)
			runs[runCount + runOffset].firstInstance += instanceCount;
		instanceCount += static_cast<uint32_t>(packet.primitives.size());
		runCount += *layerRunCount;
	}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
	preparePhase.end();
#endif
	{
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(timingRecorder, FlowUi::devSystems::TimingCategory::RendererCpu,
			FlowUi::devSystems::TimingZoneRole::Work, "flowui.renderer.commit_instance_write");
#endif
		storageSystem.commitBufferWrite(frame, write, requiredBytes);
	}
	slot.preparedEpoch = frame.epoch;
	return {.runs = runs.first(runCount),
			.bindings = bindings.first(bindingCount),
			.epoch = frame.epoch,
			.instanceCount = instanceCount,
			.originatingFrameSlot = frameSlot,
			.originatingScope = frame.scope};
}

void VulkanUiRenderer::recordPreparedFrame(VulkanContext& vk, VkCommandBuffer cmd,
										   VkExtent2D extent, VkImageView targetView,
										   uint32_t frameIndex, const PreparedUiFrame& prepared
#if FLOWUI_CONFIG_DEV_MODE
										   ,
										   FlowUi::devSystems::DevTimingRecorder* timingRecorder,
										   FlowUi::devSystems::GpuTimingCommandContext* gpuTiming
#endif
) {
	if (vk.device == VK_NULL_HANDLE)
		throw FlowUi::FlowUiException(FlowUi::makeError(FlowUi::ErrorCode::ObjectNotInitialized,
														FlowUi::ErrorSite::RendererInitialize));
#if FLOWUI_CONFIG_DEV_MODE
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
	if (prepared.originatingFrameSlot >= frameResourceCount_ || prepared.bindings.empty() ||
		!sharedByteResources_->nativeQuadBuffer)
		throw FlowUi::FlowUiException(
			FlowUi::makeError(FlowUi::ErrorCode::RendererGenerationStale,
							  FlowUi::ErrorSite::RendererConvertCommands));

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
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
			++bindingCacheCounters_.descriptorBindCommands;
			activeBundle = run.bindingBundleIndex;
		}
		FlushRun(cmd, *this, extent, run);
	}

	vkCmdEndRendering(cmd);
}

#if FLOWUI_CONFIG_DEV_MODE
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
			++bindingCacheCounters_.descriptorBindCommands;
			activeBundle = run.bindingBundleIndex;
		}
		FlushRun(commandBuffer, *this, targetExtent, run);
	}
}
#endif
