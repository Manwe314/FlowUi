#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanStorageBridge/Vma.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <span>
#include <vector>

namespace {

constexpr uint32_t target_size = 32;
constexpr VkFormat target_format = VK_FORMAT_R8G8B8A8_UNORM;
using Pixel = std::array<uint8_t, 4>;

struct ShaderDevice {
	VulkanContext context{};
	explicit ShaderDevice(const VulkanContext& source) {
		context.instance = source.instance;
		context.phys = source.phys;
		context.graphicsQFamily = source.graphicsQFamily;
		VkPhysicalDeviceVulkan12Features features{
			VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
		VkPhysicalDeviceFeatures2 available{VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2};
		available.pNext = &features;
		vkGetPhysicalDeviceFeatures2(context.phys, &available);
		if (!features.shaderSampledImageArrayNonUniformIndexing) {
			throw FlowUi::test::VulkanUnavailable(
				"quad shader test requires sampled-image nonuniform indexing");
		}
		VkPhysicalDeviceProperties properties{};
		vkGetPhysicalDeviceProperties(context.phys, &properties);
		const auto& limits = properties.limits;
		if (limits.maxPerStageDescriptorSamplers < 257 ||
			limits.maxPerStageDescriptorSampledImages < 257 ||
			limits.maxDescriptorSetSamplers < 257 || limits.maxDescriptorSetSampledImages < 257) {
			throw FlowUi::test::VulkanUnavailable(
				"quad shader test requires 257 ordinary sampled-image descriptors");
		}
		features = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES};
		features.shaderSampledImageArrayNonUniformIndexing = VK_TRUE;
		const float priority = 1;
		VkDeviceQueueCreateInfo queue{VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO};
		queue.queueFamilyIndex = context.graphicsQFamily;
		queue.queueCount = 1;
		queue.pQueuePriorities = &priority;
		VkDeviceCreateInfo info{VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO};
		info.pNext = &features;
		info.queueCreateInfoCount = 1;
		info.pQueueCreateInfos = &queue;
		FLOWUI_CHECK(vkCreateDevice(context.phys, &info, nullptr, &context.device) == VK_SUCCESS);
		vkGetDeviceQueue(context.device, context.graphicsQFamily, 0, &context.graphicsQ);
		VmaAllocatorCreateInfo allocator{};
		allocator.instance = context.instance;
		allocator.physicalDevice = context.phys;
		allocator.device = context.device;
		allocator.vulkanApiVersion = VK_API_VERSION_1_3;
		FLOWUI_CHECK(vmaCreateAllocator(&allocator, &context.allocator) == VK_SUCCESS);
	}
	~ShaderDevice() {
		if (context.allocator)
			vmaDestroyAllocator(context.allocator);
		if (context.device)
			vkDestroyDevice(context.device, nullptr);
	}
};

struct Buffer {
	VulkanContext& context;
	VkBuffer buffer{};
	VmaAllocation allocation{};
	void* mapped{};
	~Buffer() {
		if (buffer)
			vmaDestroyBuffer(context.allocator, buffer, allocation);
	}
	void create(VkDeviceSize size, VkBufferUsageFlags usage) {
		VkBufferCreateInfo info{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
		info.size = size;
		info.usage = usage;
		VmaAllocationCreateInfo allocation_info{};
		allocation_info.usage = VMA_MEMORY_USAGE_AUTO;
		allocation_info.flags =
			VMA_ALLOCATION_CREATE_HOST_ACCESS_RANDOM_BIT | VMA_ALLOCATION_CREATE_MAPPED_BIT;
		VmaAllocationInfo allocation_details{};
		FLOWUI_CHECK(vmaCreateBuffer(context.allocator, &info, &allocation_info, &buffer,
									 &allocation, &allocation_details) == VK_SUCCESS);
		mapped = allocation_details.pMappedData;
	}
	void upload(const void* source, size_t size) {
		std::memcpy(mapped, source, size);
		FLOWUI_CHECK(vmaFlushAllocation(context.allocator, allocation, 0, size) == VK_SUCCESS);
	}
};

struct Image {
	VulkanContext& context;
	VkImage image{};
	VmaAllocation allocation{};
	VkImageView view{};
	~Image() {
		if (view)
			vkDestroyImageView(context.device, view, nullptr);
		if (image)
			vmaDestroyImage(context.allocator, image, allocation);
	}
	void create(uint32_t size, VkImageUsageFlags usage, VkFormat format = target_format) {
		VkImageCreateInfo info{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
		info.imageType = VK_IMAGE_TYPE_2D;
		info.format = format;
		info.extent = {size, size, 1};
		info.mipLevels = 1;
		info.arrayLayers = 1;
		info.samples = VK_SAMPLE_COUNT_1_BIT;
		info.tiling = VK_IMAGE_TILING_OPTIMAL;
		info.usage = usage;
		VmaAllocationCreateInfo allocation_info{};
		allocation_info.usage = VMA_MEMORY_USAGE_AUTO_PREFER_DEVICE;
		FLOWUI_CHECK(vmaCreateImage(context.allocator, &info, &allocation_info, &image, &allocation,
									nullptr) == VK_SUCCESS);
		VkImageViewCreateInfo view_info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
		view_info.image = image;
		view_info.viewType = VK_IMAGE_VIEW_TYPE_2D;
		view_info.format = format;
		view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		FLOWUI_CHECK(vkCreateImageView(context.device, &view_info, nullptr, &view) == VK_SUCCESS);
	}
};

class QuadFixture {
public:
	QuadFixture(VulkanContext& context, const std::filesystem::path& shader_directory,
				VkFormat outputFormat = target_format)
		: context_(context), instance_buffer_{context}, vertex_buffer_{context}, readback_{context},
		  texture_upload_{context}, target_{context}, texture_{context},
		  outputFormat_(outputFormat) {
		instance_buffer_.create(sizeof(UiInstance), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT);
		constexpr std::array<float, 16> vertices{0, 0, 0, 0, 1, 0, 1, 0, 0, 1, 0, 1, 1, 1, 1, 1};
		vertex_buffer_.create(sizeof(vertices), VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
		vertex_buffer_.upload(vertices.data(), sizeof(vertices));
		readback_.create(target_size * target_size * sizeof(Pixel),
						 VK_BUFFER_USAGE_TRANSFER_DST_BIT);
		// The constant blue channel supplies an exact UNORM midpoint for MSDF median tests.
		std::array<Pixel, 16> texture_pixels{};
		for (uint32_t row = 0; row < 4; ++row) {
			for (uint32_t column = 0; column < 4; ++column) {
				texture_pixels[row * 4 + column] = {static_cast<uint8_t>(column * 85),
													static_cast<uint8_t>(row * 85), 128, 255};
			}
		}
		texture_upload_.create(sizeof(texture_pixels), VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
		texture_upload_.upload(texture_pixels.data(), sizeof(texture_pixels));
		target_.create(target_size,
					   VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
					   outputFormat_);
		texture_.create(4, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT);
		create_render_pass();
		create_descriptors();
		VkPushConstantRange push_range{
			VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
			sizeof(FlowUi::detail::UiPushConstants)};
		VkPipelineLayoutCreateInfo layout_info{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
		layout_info.setLayoutCount = static_cast<uint32_t>(set_layouts_.size());
		layout_info.pSetLayouts = set_layouts_.data();
		layout_info.pushConstantRangeCount = 1;
		layout_info.pPushConstantRanges = &push_range;
		FLOWUI_CHECK(vkCreatePipelineLayout(context.device, &layout_info, nullptr,
											&pipeline_layout_) == VK_SUCCESS);
		solid_pipeline_ = create_pipeline(shader_directory, "solid");
		textured_pipeline_ = create_pipeline(shader_directory, "textured");
		msdf_pipeline_ = create_pipeline(shader_directory, "msdf");
		VkCommandPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
		pool_info.queueFamilyIndex = context.graphicsQFamily;
		pool_info.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
		FLOWUI_CHECK(vkCreateCommandPool(context.device, &pool_info, nullptr, &command_pool_) ==
					 VK_SUCCESS);
		VkCommandBufferAllocateInfo allocate{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
		allocate.commandPool = command_pool_;
		allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
		allocate.commandBufferCount = 1;
		FLOWUI_CHECK(vkAllocateCommandBuffers(context.device, &allocate, &command_buffer_) ==
					 VK_SUCCESS);
		upload_texture();
	}

	~QuadFixture() {
		if (command_pool_)
			vkDestroyCommandPool(context_.device, command_pool_, nullptr);
		if (solid_pipeline_)
			vkDestroyPipeline(context_.device, solid_pipeline_, nullptr);
		if (textured_pipeline_)
			vkDestroyPipeline(context_.device, textured_pipeline_, nullptr);
		if (msdf_pipeline_)
			vkDestroyPipeline(context_.device, msdf_pipeline_, nullptr);
		if (font_array_view_)
			vkDestroyImageView(context_.device, font_array_view_, nullptr);
		if (pipeline_layout_)
			vkDestroyPipelineLayout(context_.device, pipeline_layout_, nullptr);
		if (descriptor_pool_)
			vkDestroyDescriptorPool(context_.device, descriptor_pool_, nullptr);
		for (VkDescriptorSetLayout layout : set_layouts_) {
			if (layout)
				vkDestroyDescriptorSetLayout(context_.device, layout, nullptr);
		}
		if (sampler_)
			vkDestroySampler(context_.device, sampler_, nullptr);
		if (framebuffer_)
			vkDestroyFramebuffer(context_.device, framebuffer_, nullptr);
		if (render_pass_)
			vkDestroyRenderPass(context_.device, render_pass_, nullptr);
	}

	[[nodiscard]] std::span<const Pixel> render(const UiInstance& instance, bool textured = false,
												VkRect2D scissor = {{0, 0},
																	{target_size, target_size}},
												const FlowUi::PrimitiveAntialiasingConfig& antialiasing = {},
		bool msdf = false) {
		instance_buffer_.upload(&instance, sizeof(instance));
		begin_commands();
		VkClearValue clear{};
		VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
		begin.renderPass = render_pass_;
		begin.framebuffer = framebuffer_;
		begin.renderArea.extent = {target_size, target_size};
		begin.clearValueCount = 1;
		begin.pClearValues = &clear;
		vkCmdBeginRenderPass(command_buffer_, &begin, VK_SUBPASS_CONTENTS_INLINE);
		vkCmdBindPipeline(command_buffer_, VK_PIPELINE_BIND_POINT_GRAPHICS,
						  msdf ? msdf_pipeline_ : (textured ? textured_pipeline_ : solid_pipeline_));
		vkCmdBindDescriptorSets(command_buffer_, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline_layout_,
								0, static_cast<uint32_t>(descriptor_sets_.size()),
								descriptor_sets_.data(), 0, nullptr);
		VkDeviceSize offset = 0;
		vkCmdBindVertexBuffers(command_buffer_, 0, 1, &vertex_buffer_.buffer, &offset);
		vkCmdSetScissor(command_buffer_, 0, 1, &scissor);
		const auto coverage_width_scale =
			FlowUi::detail::resolve_primitive_coverage_width_scale(antialiasing);
		FLOWUI_CHECK(coverage_width_scale.has_value());
		const FlowUi::detail::UiPushConstants push{
			target_size, target_size, 0, *coverage_width_scale};
		vkCmdPushConstants(command_buffer_, pipeline_layout_,
			VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(push), &push);
		vkCmdDraw(command_buffer_, 4, 1, 0, 0);
		vkCmdEndRenderPass(command_buffer_);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {target_size, target_size, 1};
		vkCmdCopyImageToBuffer(command_buffer_, target_.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL,
							   readback_.buffer, 1, &copy);
		VkBufferMemoryBarrier host_read{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
		host_read.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		host_read.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
		host_read.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		host_read.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		host_read.buffer = readback_.buffer;
		host_read.size = VK_WHOLE_SIZE;
		vkCmdPipelineBarrier(command_buffer_, VK_PIPELINE_STAGE_TRANSFER_BIT,
							 VK_PIPELINE_STAGE_HOST_BIT, 0, 0, nullptr, 1, &host_read, 0, nullptr);
		submit_commands();
		FLOWUI_CHECK(vmaInvalidateAllocation(context_.allocator, readback_.allocation, 0,
											 VK_WHOLE_SIZE) == VK_SUCCESS);
		return {static_cast<const Pixel*>(readback_.mapped), target_size * target_size};
	}

private:
	void create_render_pass() {
		VkAttachmentDescription attachment{};
		attachment.format = outputFormat_;
		attachment.samples = VK_SAMPLE_COUNT_1_BIT;
		attachment.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
		attachment.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
		attachment.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		attachment.finalLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
		VkAttachmentReference reference{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
		VkSubpassDescription subpass{};
		subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
		subpass.colorAttachmentCount = 1;
		subpass.pColorAttachments = &reference;
		VkSubpassDependency dependency{};
		dependency.srcSubpass = 0;
		dependency.dstSubpass = VK_SUBPASS_EXTERNAL;
		dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
		dependency.dstStageMask = VK_PIPELINE_STAGE_TRANSFER_BIT;
		dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
		dependency.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
		VkRenderPassCreateInfo info{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
		info.attachmentCount = 1;
		info.pAttachments = &attachment;
		info.subpassCount = 1;
		info.pSubpasses = &subpass;
		info.dependencyCount = 1;
		info.pDependencies = &dependency;
		FLOWUI_CHECK(vkCreateRenderPass(context_.device, &info, nullptr, &render_pass_) ==
					 VK_SUCCESS);
		VkFramebufferCreateInfo framebuffer_info{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
		framebuffer_info.renderPass = render_pass_;
		framebuffer_info.attachmentCount = 1;
		framebuffer_info.pAttachments = &target_.view;
		framebuffer_info.width = target_size;
		framebuffer_info.height = target_size;
		framebuffer_info.layers = 1;
		FLOWUI_CHECK(vkCreateFramebuffer(context_.device, &framebuffer_info, nullptr,
										 &framebuffer_) == VK_SUCCESS);
	}

	void create_descriptors() {
		VkDescriptorSetLayoutBinding storage_binding{0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1,
													 VK_SHADER_STAGE_VERTEX_BIT, nullptr};
		VkDescriptorSetLayoutCreateInfo info{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
		info.bindingCount = 1;
		info.pBindings = &storage_binding;
		FLOWUI_CHECK(vkCreateDescriptorSetLayout(context_.device, &info, nullptr,
												 &set_layouts_[0]) == VK_SUCCESS);
		std::array<VkDescriptorSetLayoutBinding, 2> texture_bindings{{
			{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
			{1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 256, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}}};
		info.bindingCount = static_cast<uint32_t>(texture_bindings.size());
		info.pBindings = texture_bindings.data();
		FLOWUI_CHECK(vkCreateDescriptorSetLayout(context_.device, &info, nullptr,
												 &set_layouts_[1]) == VK_SUCCESS);
		std::array<VkDescriptorPoolSize, 2> pool_sizes{
			{{VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1},
			 {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 257}}};
		VkDescriptorPoolCreateInfo pool_info{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
		pool_info.maxSets = 2;
		pool_info.poolSizeCount = static_cast<uint32_t>(pool_sizes.size());
		pool_info.pPoolSizes = pool_sizes.data();
		FLOWUI_CHECK(vkCreateDescriptorPool(context_.device, &pool_info, nullptr,
											&descriptor_pool_) == VK_SUCCESS);
		VkDescriptorSetAllocateInfo allocate{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
		allocate.descriptorPool = descriptor_pool_;
		allocate.descriptorSetCount = static_cast<uint32_t>(set_layouts_.size());
		allocate.pSetLayouts = set_layouts_.data();
		FLOWUI_CHECK(vkAllocateDescriptorSets(context_.device, &allocate,
											  descriptor_sets_.data()) == VK_SUCCESS);
		VkSamplerCreateInfo sampler_info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
		sampler_info.magFilter = VK_FILTER_LINEAR;
		sampler_info.minFilter = VK_FILTER_LINEAR;
		sampler_info.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		sampler_info.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		sampler_info.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
		FLOWUI_CHECK(vkCreateSampler(context_.device, &sampler_info, nullptr, &sampler_) ==
					 VK_SUCCESS);
		VkDescriptorBufferInfo buffer_info{instance_buffer_.buffer, 0, sizeof(UiInstance)};
		std::array<VkDescriptorImageInfo, 256> image_infos{};
		image_infos.fill({sampler_, texture_.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL});
		VkImageViewCreateInfo font_view_info{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
		font_view_info.image = texture_.image;
		font_view_info.viewType = VK_IMAGE_VIEW_TYPE_2D_ARRAY;
		font_view_info.format = target_format;
		font_view_info.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		FLOWUI_CHECK(vkCreateImageView(context_.device, &font_view_info, nullptr, &font_array_view_) == VK_SUCCESS);
		const VkDescriptorImageInfo font_info{sampler_, font_array_view_, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
		std::array<VkWriteDescriptorSet, 3> writes{};
		writes[0] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
		writes[0].dstSet = descriptor_sets_[0];
		writes[0].dstBinding = 0;
		writes[0].descriptorCount = 1;
		writes[0].descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER;
		writes[0].pBufferInfo = &buffer_info;
		writes[1] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
		writes[1].dstSet = descriptor_sets_[1];
		writes[1].dstBinding = 1;
		writes[1].descriptorCount = static_cast<uint32_t>(image_infos.size());
		writes[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[1].pImageInfo = image_infos.data();
		writes[2] = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET};
		writes[2].dstSet = descriptor_sets_[1];
		writes[2].dstBinding = 0;
		writes[2].descriptorCount = 1;
		writes[2].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
		writes[2].pImageInfo = &font_info;
		vkUpdateDescriptorSets(context_.device, static_cast<uint32_t>(writes.size()), writes.data(),
							   0, nullptr);
	}

	[[nodiscard]] VkShaderModule load_shader(const std::filesystem::path& path) const {
		std::ifstream stream(path, std::ios::binary | std::ios::ate);
		FLOWUI_CHECK(stream.good());
		const size_t size = static_cast<size_t>(stream.tellg());
		FLOWUI_CHECK(size % sizeof(uint32_t) == 0);
		std::vector<uint32_t> code(size / sizeof(uint32_t));
		stream.seekg(0);
		stream.read(reinterpret_cast<char*>(code.data()), static_cast<std::streamsize>(size));
		FLOWUI_CHECK(stream.good());
		VkShaderModuleCreateInfo info{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
		info.codeSize = size;
		info.pCode = code.data();
		VkShaderModule module{};
		FLOWUI_CHECK(vkCreateShaderModule(context_.device, &info, nullptr, &module) == VK_SUCCESS);
		return module;
	}

	[[nodiscard]] VkPipeline create_pipeline(const std::filesystem::path& directory,
											 std::string_view kind) const {
		const std::string prefix = "flowui_ui_" + std::string(kind);
		VkShaderModule vertex = load_shader(directory / (prefix + ".vert.spv"));
		VkShaderModule fragment = load_shader(directory / (prefix + ".frag.spv"));
		std::array<VkPipelineShaderStageCreateInfo, 2> stages{};
		stages[0] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
		stages[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
		stages[0].module = vertex;
		stages[0].pName = "main";
		stages[1] = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO};
		stages[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
		stages[1].module = fragment;
		stages[1].pName = "main";
		VkVertexInputBindingDescription binding{0, 4 * sizeof(float), VK_VERTEX_INPUT_RATE_VERTEX};
		std::array<VkVertexInputAttributeDescription, 2> attributes{
			{{0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
			 {1, 0, VK_FORMAT_R32G32_SFLOAT, 2 * sizeof(float)}}};
		VkPipelineVertexInputStateCreateInfo vertex_input{
			VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
		vertex_input.vertexBindingDescriptionCount = 1;
		vertex_input.pVertexBindingDescriptions = &binding;
		vertex_input.vertexAttributeDescriptionCount = static_cast<uint32_t>(attributes.size());
		vertex_input.pVertexAttributeDescriptions = attributes.data();
		VkPipelineInputAssemblyStateCreateInfo assembly{
			VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
		assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
		VkViewport viewport{0, 0, target_size, target_size, 0, 1};
		VkPipelineViewportStateCreateInfo viewport_info{
			VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
		viewport_info.viewportCount = 1;
		viewport_info.pViewports = &viewport;
		viewport_info.scissorCount = 1;
		VkPipelineRasterizationStateCreateInfo raster{
			VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
		raster.polygonMode = VK_POLYGON_MODE_FILL;
		raster.cullMode = VK_CULL_MODE_NONE;
		raster.lineWidth = 1;
		VkPipelineMultisampleStateCreateInfo multisample{
			VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
		multisample.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
		VkPipelineColorBlendAttachmentState attachment{};
		attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
									VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
		VkPipelineColorBlendStateCreateInfo blend{
			VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
		blend.attachmentCount = 1;
		blend.pAttachments = &attachment;
		VkDynamicState dynamic_state = VK_DYNAMIC_STATE_SCISSOR;
		VkPipelineDynamicStateCreateInfo dynamic{
			VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
		dynamic.dynamicStateCount = 1;
		dynamic.pDynamicStates = &dynamic_state;
		VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
		info.stageCount = static_cast<uint32_t>(stages.size());
		info.pStages = stages.data();
		info.pVertexInputState = &vertex_input;
		info.pInputAssemblyState = &assembly;
		info.pViewportState = &viewport_info;
		info.pRasterizationState = &raster;
		info.pMultisampleState = &multisample;
		info.pColorBlendState = &blend;
		info.pDynamicState = &dynamic;
		info.layout = pipeline_layout_;
		info.renderPass = render_pass_;
		VkPipeline pipeline{};
		const VkResult result = vkCreateGraphicsPipelines(context_.device, VK_NULL_HANDLE, 1, &info,
														  nullptr, &pipeline);
		vkDestroyShaderModule(context_.device, fragment, nullptr);
		vkDestroyShaderModule(context_.device, vertex, nullptr);
		FLOWUI_CHECK(result == VK_SUCCESS);
		return pipeline;
	}

	void begin_commands() {
		FLOWUI_CHECK(vkResetCommandBuffer(command_buffer_, 0) == VK_SUCCESS);
		VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
		begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		FLOWUI_CHECK(vkBeginCommandBuffer(command_buffer_, &begin) == VK_SUCCESS);
	}
	void submit_commands() {
		FLOWUI_CHECK(vkEndCommandBuffer(command_buffer_) == VK_SUCCESS);
		VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
		submit.commandBufferCount = 1;
		submit.pCommandBuffers = &command_buffer_;
		FLOWUI_CHECK(vkQueueSubmit(context_.graphicsQ, 1, &submit, VK_NULL_HANDLE) == VK_SUCCESS);
		FLOWUI_CHECK(vkQueueWaitIdle(context_.graphicsQ) == VK_SUCCESS);
	}
	void upload_texture() {
		begin_commands();
		VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
		barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
		barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		barrier.image = texture_.image;
		barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
		vkCmdPipelineBarrier(command_buffer_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
							 VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1,
							 &barrier);
		VkBufferImageCopy copy{};
		copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
		copy.imageExtent = {4, 4, 1};
		vkCmdCopyBufferToImage(command_buffer_, texture_upload_.buffer, texture_.image,
							   VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &copy);
		barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
		barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
		barrier.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
		barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		vkCmdPipelineBarrier(command_buffer_, VK_PIPELINE_STAGE_TRANSFER_BIT,
							 VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, 0, nullptr, 0, nullptr, 1,
							 &barrier);
		submit_commands();
	}

	VulkanContext& context_;
	Buffer instance_buffer_;
	Buffer vertex_buffer_;
	Buffer readback_;
	Buffer texture_upload_;
	Image target_;
	Image texture_;
	std::array<VkDescriptorSetLayout, 2> set_layouts_{};
	std::array<VkDescriptorSet, 2> descriptor_sets_{};
	VkRenderPass render_pass_{};
	VkFramebuffer framebuffer_{};
	VkDescriptorPool descriptor_pool_{};
	VkSampler sampler_{};
	VkPipelineLayout pipeline_layout_{};
	VkPipeline solid_pipeline_{};
	VkPipeline textured_pipeline_{};
	VkPipeline msdf_pipeline_{};
	VkImageView font_array_view_{};
	VkCommandPool command_pool_{};
	VkCommandBuffer command_buffer_{};
	VkFormat outputFormat_ = target_format;
};

[[nodiscard]] UiInstance rectangle() noexcept {
	UiInstance instance{};
	instance.x = 8.75f;
	instance.y = 8.75f;
	instance.w = 12.5f;
	instance.h = 12.5f;
	instance.colorRGBA = 0xFFFFFFFFu;
	return instance;
}

void check_alpha(std::span<const Pixel> pixels, uint32_t column, uint32_t row, int expected) {
	const int actual = pixels[row * target_size + column][3];
	if (std::abs(actual - expected) > 1) {
		throw FlowUi::test::CheckFailure(
			"alpha at (" + std::to_string(column) + ", " + std::to_string(row) + "): expected " +
			std::to_string(expected) + ", actual " + std::to_string(actual));
	}
}

void check_outer_feather(QuadFixture& fixture, bool textured, bool border, bool rounded) {
	UiInstance instance = rectangle();
	if (border) {
		instance.solidMode = 1;
		instance.borderL = instance.borderT = instance.borderR = instance.borderB = 2;
	}
	if (rounded)
		instance.r0 = instance.r1 = instance.r2 = instance.r3 = 3;
	const auto pixels = fixture.render(instance, textured);
	std::cout << "Exterior alpha (left, right, top, bottom): "
			  << static_cast<int>(pixels[15 * target_size + 8][3]) << ", "
			  << static_cast<int>(pixels[15 * target_size + 21][3]) << ", "
			  << static_cast<int>(pixels[8 * target_size + 15][3]) << ", "
			  << static_cast<int>(pixels[21 * target_size + 15][3]) << '\n';
	check_alpha(pixels, 8, 15, 64);
	check_alpha(pixels, 21, 15, 64);
	check_alpha(pixels, 15, 8, 64);
	check_alpha(pixels, 15, 21, 64);
	check_alpha(pixels, 7, 15, 0);
	check_alpha(pixels, 22, 15, 0);
	check_alpha(pixels, 15, 7, 0);
	check_alpha(pixels, 15, 22, 0);
	check_alpha(pixels, 9, 15, 255);
	check_alpha(pixels, 15, 15, border ? 0 : 255);
	if (rounded)
		check_alpha(pixels, 8, 8, 0);
}

[[nodiscard]] float linearComponent(uint8_t component) noexcept {
	const float encoded = static_cast<float>(component) / 255.0f;
	return encoded <= 0.04045f ? encoded / 12.92f : std::pow((encoded + 0.055f) / 1.055f, 2.4f);
}

[[nodiscard]] int encodedComponent(float component) noexcept {
	const float encoded = component <= 0.0031308f
							  ? component * 12.92f
							  : 1.055f * std::pow(component, 1.0f / 2.4f) - 0.055f;
	return static_cast<int>(std::lround(encoded * 255.0f));
}

void check_authored_color_precision(QuadFixture& fixture) {
	for (const uint8_t component : std::array<uint8_t, 4>{8, 32, 128, 240}) {
		for (const uint8_t opacity : std::array<uint8_t, 3>{0, 128, 255}) {
			UiInstance instance = rectangle();
			instance.colorRGBA = uint32_t(component) * 0x00010101u | (uint32_t(opacity) << 24u);
			const auto pixels = fixture.render(instance);
			const auto& pixel = pixels[15 * target_size + 15];
			const int expected =
				encodedComponent(linearComponent(component) * float(opacity) / 255.0f);
			for (size_t channel = 0; channel < 3; ++channel)
				FLOWUI_CHECK(std::abs(int(pixel[channel]) - expected) <= 1);
			FLOWUI_CHECK(pixel[3] == opacity);
			if (component == 8 && opacity == 128)
				FLOWUI_CHECK(pixel[0] > 0);
		}
	}
}

void check_premultiplied_glyph_color(QuadFixture& fixture) {
	constexpr VkRect2D fullScissor{{0, 0}, {target_size, target_size}};
	UiInstance glyph = rectangle();
	glyph.r0 = 4;
	const Pixel reference =
		fixture.render(glyph, false, fullScissor, {}, true)[15 * target_size + 15];
	glyph.colorRGBA = 0x80808080u;
	const Pixel tinted = fixture.render(glyph, false, fullScissor, {}, true)[15 * target_size + 15];
	const float multiplier = linearComponent(128) * (128.0f / 255.0f);
	for (size_t channel = 0; channel < 3; ++channel)
		FLOWUI_CHECK(std::abs(int(tinted[channel]) - int(std::lround(reference[3] * multiplier))) <=
					 1);
	FLOWUI_CHECK(std::abs(int(tinted[3]) - int(std::lround(reference[3] * (128.0f / 255.0f)))) <=
				 1);
}

void check_premultiplied_tint(QuadFixture& fixture) {
	UiInstance instance = rectangle();
	const Pixel untinted = fixture.render(instance, true)[15 * target_size + 15];
	instance.solidMode = 1;
	instance.colorRGBA = 0x80808080u;
	const Pixel tinted = fixture.render(instance, true)[15 * target_size + 15];
	const float multiplier = linearComponent(128) * (128.0f / 255.0f);
	for (size_t channel = 0; channel < 3; ++channel)
		FLOWUI_CHECK(
			std::abs(int(tinted[channel]) - int(std::lround(untinted[channel] * multiplier))) <= 1);
	FLOWUI_CHECK(tinted[3] == 128);
}

void check_texture_mapping(QuadFixture& fixture, bool flipped,
						   const FlowUi::PrimitiveAntialiasingConfig& antialiasing = {}) {
	UiInstance instance = rectangle();
	instance.w = instance.h = 12;
	if (flipped) {
		instance.uv0x = instance.uv0y = 1;
		instance.uv1x = instance.uv1y = 0;
	}
	constexpr VkRect2D fullScissor{{0, 0}, {target_size, target_size}};
	const auto solidPixels = fixture.render(instance, false, fullScissor, antialiasing);
	const std::vector<Pixel> coverageReference(solidPixels.begin(), solidPixels.end());
	const auto pixels = fixture.render(instance, true, fullScissor, antialiasing);
	for (uint32_t row = 10; row <= 18; row += 4) {
		for (uint32_t column = 10; column <= 18; column += 4) {
			float horizontal = (static_cast<float>(column) + 0.5f - instance.x) / instance.w;
			float vertical = (static_cast<float>(row) + 0.5f - instance.y) / instance.h;
			if (flipped) {
				horizontal = 1 - horizontal;
				vertical = 1 - vertical;
			}
			// The opaque source's filtered color is attenuated by independently rendered coverage.
			const uint8_t coverageAlpha = coverageReference[row * target_size + column][3];
			const float coverage = static_cast<float>(coverageAlpha) / 255.0f;
			FLOWUI_CHECK(pixels[row * target_size + column][3] == coverageAlpha);
			const int expected_red = static_cast<int>(
				std::lround(std::clamp(horizontal * 4 - 0.5f, 0.0f, 3.0f) * 85 * coverage));
			const int expected_green = static_cast<int>(
				std::lround(std::clamp(vertical * 4 - 0.5f, 0.0f, 3.0f) * 85 * coverage));
			FLOWUI_CHECK(std::abs(static_cast<int>(pixels[row * target_size + column][0]) -
								  expected_red) <= 1);
			FLOWUI_CHECK(std::abs(static_cast<int>(pixels[row * target_size + column][1]) -
								  expected_green) <= 1);
		}
	}
}

void check_cropped_texture(QuadFixture& fixture) {
	UiInstance instance = rectangle();
	instance.w = instance.h = 4.5f;
	instance.uv0x = instance.uv0y = 0.375f;
	instance.uv1x = instance.uv1y = 0.625f;
	const auto pixels = fixture.render(instance, true);
	check_alpha(pixels, 8, 10, 64);
	check_alpha(pixels, 13, 10, 64);
	FLOWUI_CHECK(std::abs(int(pixels[10 * target_size + 8][0]) - 21) <= 1);
	FLOWUI_CHECK(std::abs(int(pixels[10 * target_size + 13][0]) - 43) <= 1);
	FLOWUI_CHECK(std::abs(int(pixels[8 * target_size + 10][1]) - 21) <= 1);
	FLOWUI_CHECK(std::abs(int(pixels[13 * target_size + 10][1]) - 43) <= 1);
}

void check_configurable_coverage(QuadFixture& fixture, bool textured) {
	constexpr VkRect2D full_scissor{{0, 0}, {target_size, target_size}};
	const UiInstance instance = rectangle();
	const auto default_pixels = fixture.render(instance, textured);
	const std::vector<Pixel> default_copy(default_pixels.begin(), default_pixels.end());
	const auto explicit_defaults = fixture.render(instance, textured, full_scissor,
		{.coverage_width_scale = 1.0f, .enabled = true});
	FLOWUI_CHECK(std::equal(default_copy.begin(), default_copy.end(), explicit_defaults.begin()));

	int previous_outer_alpha = -1;
	for (const float width_scale : {0.5f, 1.0f, 2.0f, 4.0f}) {
		const auto pixels = fixture.render(instance, textured, full_scissor,
			{.coverage_width_scale = width_scale});
		const int expected_alpha = static_cast<int>(std::lround(
			std::clamp(0.5f - 0.25f / width_scale, 0.0f, 1.0f) * 255.0f));
		check_alpha(pixels, 8, 15, expected_alpha);
		check_alpha(pixels, 21, 15, expected_alpha);
		check_alpha(pixels, 15, 8, expected_alpha);
		check_alpha(pixels, 15, 21, expected_alpha);
		const int outer_alpha = pixels[15 * target_size + 8][3];
		FLOWUI_CHECK(outer_alpha > previous_outer_alpha);
		previous_outer_alpha = outer_alpha;
		check_alpha(pixels, 15, 15, 255);
	}

	const auto wide_pixels = fixture.render(instance, textured, full_scissor,
		{.coverage_width_scale = 4.0f});
	check_alpha(wide_pixels, 7, 15, 48);
	check_alpha(wide_pixels, 22, 15, 48);
	check_alpha(wide_pixels, 15, 7, 48);
	check_alpha(wide_pixels, 15, 22, 48);
	check_alpha(wide_pixels, 6, 15, 0);

	for (const bool rounded : {false, true}) {
		UiInstance hard_instance = instance;
		if (rounded) {
			hard_instance.r0 = 1.0f;
			hard_instance.r1 = 2.0f;
			hard_instance.r2 = 3.0f;
			hard_instance.r3 = 4.0f;
		}
		const auto hard_pixels = fixture.render(hard_instance, textured, full_scissor,
			{.coverage_width_scale = 4.0f, .enabled = false});
		FLOWUI_CHECK(std::all_of(hard_pixels.begin(), hard_pixels.end(),
			[](const Pixel& pixel) { return pixel[3] == 0 || pixel[3] == 255; }));
		check_alpha(hard_pixels, 8, 15, 0);
		check_alpha(hard_pixels, 9, 15, 255);
	}
}

void check_wide_border(QuadFixture& fixture) {
	UiInstance instance = rectangle();
	instance.solidMode = 1;
	instance.borderL = 2;
	instance.borderT = 3;
	instance.borderR = 1;
	instance.borderB = 2;
	const auto pixels = fixture.render(instance, false, {{0, 0}, {target_size, target_size}},
		{.coverage_width_scale = 2.0f});
	check_alpha(pixels, 8, 15, 96);
	check_alpha(pixels, 10, 15, 159);
	check_alpha(pixels, 11, 15, 32);
	check_alpha(pixels, 15, 15, 0);
}

void check_framebuffer_scaling(QuadFixture& fixture, bool textured) {
	for (const float width : {6.5f, 12.5f, 16.5f}) {
		UiInstance instance = rectangle();
		instance.w = width;
		instance.h = 8.5f;
		const auto pixels = fixture.render(instance, textured, {{0, 0}, {target_size, target_size}},
			{.coverage_width_scale = 2.0f});
		check_alpha(pixels, 8, 12, 96);
		check_alpha(pixels, 10, 8, 96);
		check_alpha(pixels, 10, 17, 96);
	}
}

void check_unchanged_glyph_coverage(QuadFixture& fixture) {
	constexpr VkRect2D full_scissor{{0, 0}, {target_size, target_size}};
	UiInstance glyph = rectangle();
	// Put the atlas midpoint on pixel centers so the MSDF transition is sampled.
	glyph.x = glyph.y = 8.25f;
	glyph.r0 = 4.0f;
	const auto baseline = fixture.render(glyph, false, full_scissor, {}, true);
	const std::vector<Pixel> baseline_copy(baseline.begin(), baseline.end());
	// UNORM encodes the midpoint as 128/255, whose distance from 0.5 is
	// amplified by the glyph reconstruction range before target quantization.
	constexpr float encoded_midpoint = 128.0f / 255.0f;
	constexpr float atlas_side = 4.0f;
	const float screen_pixel_range =
		std::max(0.5f * glyph.r0 / atlas_side * (glyph.w + glyph.h), 1.0f);
	const int midpoint_alpha = static_cast<int>(std::lround(
		std::clamp(screen_pixel_range * (encoded_midpoint - 0.5f) + 0.5f, 0.0f, 1.0f) * 255.0f));
	check_alpha(baseline_copy, 10, 10, 0);
	check_alpha(baseline_copy, 14, 17, midpoint_alpha);
	check_alpha(baseline_copy, 17, 14, midpoint_alpha);
	check_alpha(baseline_copy, 17, 17, 255);
	FLOWUI_CHECK(std::any_of(baseline_copy.begin(), baseline_copy.end(),
		[](const Pixel& pixel) { return pixel[3] > 0 && pixel[3] < 255; }));
	for (const float width_scale : {0.0f, 0.5f, 2.0f, 4.0f}) {
		const auto pixels = fixture.render(glyph, false, full_scissor,
			{.coverage_width_scale = std::max(0.5f, width_scale), .enabled = width_scale > 0.0f}, true);
		FLOWUI_CHECK(std::equal(baseline_copy.begin(), baseline_copy.end(), pixels.begin()));
	}
}

void check_reference_equivalence(QuadFixture& fixture, QuadFixture& reference) {
	constexpr VkRect2D full_scissor{{0, 0}, {target_size, target_size}};
	for (const bool textured : {false, true}) {
		for (const bool border : {false, true}) {
			for (const bool rounded : {false, true}) {
				UiInstance instance = rectangle();
				instance.colorRGBA = 0xA0C08040u;
				instance.solidMode = border ? 1u : 0u;
				instance.borderL = 1.25f;
				instance.borderT = 2.5f;
				instance.borderR = 3.75f;
				instance.borderB = 0.5f;
				if (rounded) {
					instance.r0 = 1.5f;
					instance.r1 = 2.5f;
					instance.r2 = 4.5f;
					instance.r3 = 3.5f;
				}
				const auto expected = reference.render(instance, textured);
				const auto actual = fixture.render(instance, textured);
				FLOWUI_CHECK(std::equal(expected.begin(), expected.end(), actual.begin()));
			}
		}
	}
	UiInstance glyph = rectangle();
	// Put the atlas midpoint on pixel centers so the MSDF transition is sampled.
	glyph.x = glyph.y = 8.25f;
	glyph.r0 = 4.0f;
	const auto expected = reference.render(glyph, false, full_scissor, {}, true);
	for (const float width_scale : {0.0f, 0.5f, 1.0f, 2.0f, 4.0f}) {
		const auto actual = fixture.render(glyph, false, full_scissor,
			{.coverage_width_scale = std::max(0.5f, width_scale), .enabled = width_scale > 0.0f}, true);
		FLOWUI_CHECK(std::equal(expected.begin(), expected.end(), actual.begin()));
	}
}

} // namespace

int main(int argument_count, char** arguments) {
	try {
		FlowUi::test::HeadlessVulkanFixture device;
		ShaderDevice shader_device(device.context());
		std::cout << "Vulkan device: " << device.deviceName() << '\n';
		const std::filesystem::path shader_directory =
			argument_count > 1 ? arguments[1] : FLOWUI_ANTIALIASING_SHADER_DIRECTORY;
		QuadFixture fixture(shader_device.context, shader_directory);
		FlowUi::test::Runner runner;
		runner.run("authored sRGB colors retain dark and translucent precision", [&] {
			QuadFixture srgbFixture(shader_device.context, shader_directory,
									VK_FORMAT_R8G8B8A8_SRGB);
			check_authored_color_precision(srgbFixture);
		});
		runner.run("image tint uses linear RGB and premultiplied opacity",
				   [&] { check_premultiplied_tint(fixture); });
		runner.run("glyph color and opacity follow premultiplied coverage",
				   [&] { check_premultiplied_glyph_color(fixture); });
		runner.run("solid outer feather on all four edges",
				   [&] { check_outer_feather(fixture, false, false, false); });
		runner.run("border outer feather and hollow interior",
				   [&] { check_outer_feather(fixture, false, true, false); });
		runner.run("rounded solid preserves feather and shape",
				   [&] { check_outer_feather(fixture, false, false, true); });
		runner.run("rounded border preserves feather and shape",
				   [&] { check_outer_feather(fixture, false, true, true); });
		runner.run("textured outer feather on all four edges",
				   [&] { check_outer_feather(fixture, true, false, false); });
		runner.run("rounded textured outer feather",
				   [&] { check_outer_feather(fixture, true, false, true); });
		runner.run("texture coordinates retain original mapping",
				   [&] { check_texture_mapping(fixture, false); });
		runner.run("flipped texture coordinates retain mapping",
				   [&] { check_texture_mapping(fixture, true); });
		runner.run("feather samples cropped texture edge", [&] { check_cropped_texture(fixture); });
		runner.run("solid configurable linear coverage", [&] { check_configurable_coverage(fixture, false); });
		runner.run("textured configurable linear coverage", [&] { check_configurable_coverage(fixture, true); });
		runner.run("wide asymmetric border keeps hollow interior", [&] { check_wide_border(fixture); });
		runner.run("solid coverage is measured in framebuffer pixels", [&] { check_framebuffer_scaling(fixture, false); });
		runner.run("textured coverage is measured in framebuffer pixels", [&] { check_framebuffer_scaling(fixture, true); });
		runner.run("texture mapping survives changed and disabled coverage", [&] {
			for (const float width_scale : {0.0f, 0.5f, 2.0f, 4.0f}) {
				const FlowUi::PrimitiveAntialiasingConfig config{
					.coverage_width_scale = std::max(0.5f, width_scale), .enabled = width_scale > 0.0f};
				check_texture_mapping(fixture, false, config);
				check_texture_mapping(fixture, true, config);
			}
		});
		runner.run("wider coverage respects explicit scissors", [&] {
			const auto pixels = fixture.render(rectangle(), false, {{9, 9}, {12, 12}},
				{.coverage_width_scale = 4.0f});
			check_alpha(pixels, 7, 15, 0);
			check_alpha(pixels, 8, 15, 0);
			check_alpha(pixels, 21, 15, 0);
			check_alpha(pixels, 9, 15, 175);
		});
		runner.run("translucent wide edges retain source alpha", [&] {
			UiInstance instance = rectangle();
			instance.colorRGBA = 0x80FFFFFFu;
			const auto pixels = fixture.render(instance, false, {{0, 0}, {target_size, target_size}},
				{.coverage_width_scale = 2.0f});
			check_alpha(pixels, 8, 15, 48);
			check_alpha(pixels, 15, 15, 128);
		});
		runner.run("explicit scissor still clips feather", [&] {
			const auto pixels = fixture.render(rectangle(), false, {{9, 9}, {12, 12}});
			check_alpha(pixels, 8, 15, 0);
			check_alpha(pixels, 21, 15, 0);
			check_alpha(pixels, 9, 15, 255);
		});
		runner.run("degenerate quads remain invisible", [&] {
			for (bool zero_width : {false, true}) {
				UiInstance instance = rectangle();
				if (zero_width)
					instance.w = 0;
				else
					instance.h = 0;
				const auto pixels = fixture.render(instance);
				FLOWUI_CHECK(std::all_of(pixels.begin(), pixels.end(),
										 [](const Pixel& pixel) { return pixel[3] == 0; }));
			}
		});
		runner.run("primitive coverage settings leave glyph output unchanged", [&] {
			check_unchanged_glyph_coverage(fixture);
		});
		if (argument_count > 2) {
			QuadFixture reference(shader_device.context, arguments[2]);
			runner.run("default primitives and glyphs match reference shaders pixel for pixel", [&] {
				check_reference_equivalence(fixture, reference);
			});
		}
		return runner.finish();
	} catch (const FlowUi::test::VulkanUnavailable& error) {
		std::cerr << "Vulkan unavailable: " << error.what() << '\n';
#if FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
		return 1;
#else
		return 77;
#endif
	} catch (const std::exception& error) {
		std::cerr << "[FAIL] antialiasing fixture: " << error.what() << '\n';
		return 1;
	}
}
