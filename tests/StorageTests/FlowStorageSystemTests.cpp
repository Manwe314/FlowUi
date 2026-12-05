#include "FlowUi/Private/Contracts/renderer/RendererCompletionProof.hpp"
#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"

#include <algorithm>
#include <array>
#include <barrier>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <limits>
#include <new>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_UiRenderer.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/Vma.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanRendererResourceCache.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanResourceOps.hpp"
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#include "FlowUi/Private/Core/memory/PersistentRecord.hpp"

namespace bindingAllocationProbe {

thread_local bool enabled = false;
thread_local bool failAllocations = false;
thread_local size_t allocationCount = 0;

void observeAllocation() {
	if (!enabled)
		return;
	++allocationCount;
	if (failAllocations)
		throw std::bad_alloc{};
}

class Scope final {
public:
	explicit Scope(bool shouldFail = false) noexcept {
		allocationCount = 0;
		failAllocations = shouldFail;
		enabled = true;
	}
	~Scope() noexcept {
		enabled = false;
		failAllocations = false;
	}
	Scope(const Scope&) = delete;
	Scope& operator=(const Scope&) = delete;
	[[nodiscard]] size_t count() const noexcept { return allocationCount; }
};

} // namespace bindingAllocationProbe

// Replace C++ allocation entry points for this executable only. Driver malloc
// traffic is outside this probe; no test allocation assertion runs while enabled.
void* operator new(size_t bytes) {
	bindingAllocationProbe::observeAllocation();
	if (void* memory = std::malloc(bytes == 0 ? 1 : bytes))
		return memory;
	throw std::bad_alloc{};
}

void* operator new[](size_t bytes) {
	return ::operator new(bytes);
}

void operator delete(void* memory) noexcept {
	std::free(memory);
}

void operator delete[](void* memory) noexcept {
	std::free(memory);
}

void* operator new(size_t bytes, std::align_val_t alignment) {
	bindingAllocationProbe::observeAllocation();
	const size_t alignmentBytes = static_cast<size_t>(alignment);
	const size_t requestedBytes = bytes == 0 ? alignmentBytes : bytes;
	const size_t remainder = requestedBytes % alignmentBytes;
	const size_t padding = remainder == 0 ? 0 : alignmentBytes - remainder;
	if (requestedBytes > std::numeric_limits<size_t>::max() - padding)
		throw std::bad_alloc{};
	if (void* memory = std::aligned_alloc(alignmentBytes, requestedBytes + padding))
		return memory;
	throw std::bad_alloc{};
}

void* operator new[](size_t bytes, std::align_val_t alignment) {
	return ::operator new(bytes, alignment);
}

void operator delete(void* memory, std::align_val_t) noexcept {
	std::free(memory);
}

void operator delete[](void* memory, std::align_val_t) noexcept {
	std::free(memory);
}

namespace {

using FlowUi::detail::storage::AccessMode;
using FlowUi::detail::storage::AllocationTag;
using FlowUi::detail::storage::BlobHandle;
using FlowUi::detail::storage::BufferDesc;
using FlowUi::detail::storage::BufferHandle;
using FlowUi::detail::storage::BufferUsage;
using FlowUi::detail::storage::BufferWriteMode;
using FlowUi::detail::storage::BufferWriteView;
using FlowUi::detail::storage::createTypedPersistentRecord;
using FlowUi::detail::storage::currentStorageInterfaceVersion;
using FlowUi::detail::storage::DescriptorWriteRecord;
using FlowUi::detail::storage::FlowStorageSystem;
using FlowUi::detail::storage::FrameStorageDesc;
using FlowUi::detail::storage::ImageDesc;
using FlowUi::detail::storage::ImageHandle;
using FlowUi::detail::storage::ImageUsage;
using FlowUi::detail::storage::ImageViewDesc;
using FlowUi::detail::storage::ImageViewHandle;
using FlowUi::detail::storage::ManagerRecordDesc;
using FlowUi::detail::storage::ManagerRecordHandle;
using FlowUi::detail::storage::MemoryClass;
using FlowUi::detail::storage::MemoryPreference;
using FlowUi::detail::storage::NativeImageViewInfo;
using FlowUi::detail::storage::PersistentRecordCreateInfo;
using FlowUi::detail::storage::PersistentRecordHandle;
using FlowUi::detail::storage::PixelFormat;
using FlowUi::detail::storage::ResourceDomain;
using FlowUi::detail::storage::ResourceKey;
using FlowUi::detail::storage::ResourceKind;
using FlowUi::detail::storage::ResourceSharing;
using FlowUi::detail::storage::ResourceState;
using FlowUi::detail::storage::ResourceUse;
using FlowUi::detail::storage::SamplerDesc;
using FlowUi::detail::storage::SamplerHandle;
using FlowUi::detail::storage::StorageCapability;
using FlowUi::detail::storage::StorageConfig;
using FlowUi::detail::storage::TextureHandle;
using FlowUi::detail::storage::TextureViewDesc;
using FlowUi::detail::storage::typedPersistentRecord;
using FlowUi::detail::storage::WindowStorageDesc;

namespace native = FlowUi::detail::renderer;
using RendererLayoutHandle =
	FlowUi::detail::storage::NativeObjectGroupHandle<native::VulkanLayoutGroup>;
using RendererPipelineBundleHandle =
	FlowUi::detail::storage::NativeObjectGroupHandle<native::VulkanPipelineGroup>;
using RendererLayoutKey = native::VulkanLayoutKey;
using RendererPipelineKey = native::VulkanPipelineKey;
using WindowDescriptorBundleHandle = FlowUi::detail::storage::RendererBindingHandle;
struct NativeRendererLayout {
	VkDescriptorSetLayout globalsSetLayout{}, texturesSetLayout{};
	VkPipelineLayout pipelineLayout{};
};
struct NativeRendererPipelineBundle {
	VkPipelineLayout pipelineLayout{};
	std::array<VkPipeline, 3> pipelines{};
};
struct NativeWindowDescriptorBundle {
	VkDescriptorPool descriptorPool{};
	std::vector<VkDescriptorSet> globalsSets{}, textureSets{};
	uint32_t descriptorCapacity = 0;
};
struct WindowDescriptorBundleDesc {
	FlowUi::WindowId window = FlowUi::InvalidWindowId;
	RendererLayoutHandle layout{};
	uint32_t framesInFlight = 0, descriptorCapacity = 0;
};

struct ManagerRecordTestState {
	int value = 0;
	int* destroyed = nullptr;
	~ManagerRecordTestState() { if (destroyed) ++*destroyed; }
};

struct ManagerRecordTestArgs { int value = 0; int* destroyed = nullptr; };

ManagerRecordDesc managerRecordDesc(ResourceKey key, ManagerRecordTestArgs& args) {
	return ManagerRecordDesc{
		.key = key,
		.bytes = sizeof(ManagerRecordTestState),
		.alignment = alignof(ManagerRecordTestState),
		.construct = +[](void* destination, void* userData) {
			const auto& values = *static_cast<ManagerRecordTestArgs*>(userData);
			::new (destination) ManagerRecordTestState{values.value, values.destroyed};
		},
		.destroy = +[](void* object) noexcept { static_cast<ManagerRecordTestState*>(object)->~ManagerRecordTestState(); },
		.userData = &args,
		.kind = ResourceKind::ManagerRoot,
	};
}

struct PersistentRecordTestHeader {
	static inline int constructions = 0;
	static inline int destructions = 0;

	uint64_t marker = 0;
	size_t payloadOffset = 0;

	PersistentRecordTestHeader() noexcept { ++constructions; }
	~PersistentRecordTestHeader() noexcept { ++destructions; }

	static void resetCounts() noexcept {
		constructions = 0;
		destructions = 0;
	}
};

struct alignas(64) PersistentRecordTestPayload {
	static inline int constructions = 0;
	static inline int destructions = 0;

	int value = 0;
	int* destructionCounter = nullptr;

	PersistentRecordTestPayload(int initialValue, int* destroyed) noexcept
		: value(initialValue), destructionCounter(destroyed) {
		++constructions;
	}
	PersistentRecordTestPayload(const PersistentRecordTestPayload&) = delete;
	PersistentRecordTestPayload& operator=(const PersistentRecordTestPayload&) = delete;
	PersistentRecordTestPayload(PersistentRecordTestPayload&&) = delete;
	PersistentRecordTestPayload& operator=(PersistentRecordTestPayload&&) = delete;
	~PersistentRecordTestPayload() noexcept {
		++destructions;
		if (destructionCounter) ++*destructionCounter;
	}

	static void resetCounts() noexcept {
		constructions = 0;
		destructions = 0;
	}
};

struct ThrowingPersistentPayload {
	ThrowingPersistentPayload() { throw std::runtime_error("injected payload construction failure"); }
	~ThrowingPersistentPayload() noexcept = default;
};

template <typename Handle>
[[nodiscard]] Handle nativeBits(Handle handle) noexcept {
	return handle;
}

void requireVk(VkResult result, std::string_view operation) {
	if (result == VK_SUCCESS) return;
	throw std::runtime_error(
		std::string(operation) + " failed with VkResult " + std::to_string(static_cast<int>(result)));
}

class OwnedRendererLayout {
public:
	OwnedRendererLayout(VulkanContext& context, uint32_t textureCapacity)
		: context_(&context) {
		try {
			VkDescriptorSetLayoutBinding globalsBinding{};
			globalsBinding.binding = 0;
			globalsBinding.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER;
			globalsBinding.descriptorCount = 1;
			globalsBinding.stageFlags = VK_SHADER_STAGE_VERTEX_BIT;

			VkDescriptorSetLayoutCreateInfo globalsInfo{};
			globalsInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
			globalsInfo.bindingCount = 1;
			globalsInfo.pBindings = &globalsBinding;
			requireVk(vkCreateDescriptorSetLayout(
				context_->device, &globalsInfo, nullptr, &globalsSetLayout_),
				"vkCreateDescriptorSetLayout(globals)");

			VkDescriptorSetLayoutBinding texturesBinding{};
			texturesBinding.binding = 0;
			texturesBinding.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
			texturesBinding.descriptorCount = textureCapacity;
			texturesBinding.stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;

			VkDescriptorSetLayoutCreateInfo texturesInfo{};
			texturesInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
			texturesInfo.bindingCount = 1;
			texturesInfo.pBindings = &texturesBinding;
			requireVk(vkCreateDescriptorSetLayout(
				context_->device, &texturesInfo, nullptr, &texturesSetLayout_),
				"vkCreateDescriptorSetLayout(textures)");

			const std::array setLayouts{globalsSetLayout_, texturesSetLayout_};
			VkPipelineLayoutCreateInfo pipelineInfo{};
			pipelineInfo.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
			pipelineInfo.setLayoutCount = static_cast<uint32_t>(setLayouts.size());
			pipelineInfo.pSetLayouts = setLayouts.data();
			requireVk(vkCreatePipelineLayout(
				context_->device, &pipelineInfo, nullptr, &pipelineLayout_),
				"vkCreatePipelineLayout");
		} catch (...) {
			reset();
			throw;
		}
	}

	~OwnedRendererLayout() { reset(); }

	OwnedRendererLayout(const OwnedRendererLayout&) = delete;
	OwnedRendererLayout& operator=(const OwnedRendererLayout&) = delete;

	[[nodiscard]] NativeRendererLayout native() const noexcept {
		return NativeRendererLayout{
			.globalsSetLayout = nativeBits(globalsSetLayout_),
			.texturesSetLayout = nativeBits(texturesSetLayout_),
			.pipelineLayout = nativeBits(pipelineLayout_),
		};
	}

	[[nodiscard]] native::VulkanLayoutGroup
	takeGroup(native::VulkanResourceOps& operations) noexcept {
		owns_ = false;
		return {context_->device,  operations.domainIdentity(), operations.deviceEpoch(),
				globalsSetLayout_, texturesSetLayout_,			pipelineLayout_};
	}

	[[nodiscard]] VkDescriptorSetLayout globalsSetLayout() const noexcept { return globalsSetLayout_; }
	[[nodiscard]] VkDescriptorSetLayout texturesSetLayout() const noexcept { return texturesSetLayout_; }
	[[nodiscard]] VkPipelineLayout pipelineLayout() const noexcept { return pipelineLayout_; }
	void releaseToStorage() noexcept { owns_ = false; }

private:
	void reset() noexcept {
		if (!owns_ || context_ == nullptr || context_->device == VK_NULL_HANDLE) return;
		if (pipelineLayout_ != VK_NULL_HANDLE) {
			vkDestroyPipelineLayout(context_->device, pipelineLayout_, nullptr);
		}
		if (texturesSetLayout_ != VK_NULL_HANDLE) {
			vkDestroyDescriptorSetLayout(context_->device, texturesSetLayout_, nullptr);
		}
		if (globalsSetLayout_ != VK_NULL_HANDLE) {
			vkDestroyDescriptorSetLayout(context_->device, globalsSetLayout_, nullptr);
		}
		pipelineLayout_ = VK_NULL_HANDLE;
		texturesSetLayout_ = VK_NULL_HANDLE;
		globalsSetLayout_ = VK_NULL_HANDLE;
	}

	VulkanContext* context_ = nullptr;
	VkDescriptorSetLayout globalsSetLayout_ = VK_NULL_HANDLE;
	VkDescriptorSetLayout texturesSetLayout_ = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout_ = VK_NULL_HANDLE;
	bool owns_ = true;
};

class OwnedDescriptorPool {
public:
	OwnedDescriptorPool(
		VulkanContext& context,
		VkDescriptorSetLayout globalsLayout,
		VkDescriptorSetLayout texturesLayout,
		uint32_t framesInFlight,
		uint32_t textureCapacity)
		: context_(&context) {
		const std::array poolSizes{
			VkDescriptorPoolSize{VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, framesInFlight},
			VkDescriptorPoolSize{
				VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, framesInFlight * textureCapacity},
		};
		VkDescriptorPoolCreateInfo poolInfo{};
		poolInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
		poolInfo.maxSets = framesInFlight * 2u;
		poolInfo.poolSizeCount = static_cast<uint32_t>(poolSizes.size());
		poolInfo.pPoolSizes = poolSizes.data();
		requireVk(vkCreateDescriptorPool(context_->device, &poolInfo, nullptr, &pool_),
			"vkCreateDescriptorPool");

		try {
			std::vector<VkDescriptorSetLayout> layouts(framesInFlight * 2u, globalsLayout);
			std::fill(layouts.begin() + framesInFlight, layouts.end(), texturesLayout);
			std::vector<VkDescriptorSet> sets(layouts.size(), VK_NULL_HANDLE);
			VkDescriptorSetAllocateInfo allocateInfo{};
			allocateInfo.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
			allocateInfo.descriptorPool = pool_;
			allocateInfo.descriptorSetCount = static_cast<uint32_t>(layouts.size());
			allocateInfo.pSetLayouts = layouts.data();
			requireVk(vkAllocateDescriptorSets(context_->device, &allocateInfo, sets.data()),
				"vkAllocateDescriptorSets");
			globalsSets_.reserve(framesInFlight);
			textureSets_.reserve(framesInFlight);
			for (uint32_t index = 0; index < framesInFlight; ++index) {
				globalsSets_.push_back(nativeBits(sets[index]));
				textureSets_.push_back(nativeBits(sets[index + framesInFlight]));
			}
		} catch (...) {
			reset();
			throw;
		}
	}

	~OwnedDescriptorPool() { reset(); }

	OwnedDescriptorPool(const OwnedDescriptorPool&) = delete;
	OwnedDescriptorPool& operator=(const OwnedDescriptorPool&) = delete;

	[[nodiscard]] NativeWindowDescriptorBundle native() const noexcept {
		return NativeWindowDescriptorBundle{
			.descriptorPool = nativeBits(pool_),
			.globalsSets = globalsSets_,
			.textureSets = textureSets_,
		};
	}

	[[nodiscard]] native::VulkanBindingGroup takeGroup(native::VulkanResourceOps& operations) {
		// Copy test observers before transferring the sole pool ownership.
		auto globals = globalsSets_;
		auto textures = textureSets_;
		owns_ = false;
		return {context_->device,	operations.domainIdentity(), operations.deviceEpoch(), pool_,
				std::move(globals), std::move(textures)};
	}

	[[nodiscard]] VkDescriptorPool poolBits() const noexcept { return nativeBits(pool_); }
	[[nodiscard]] std::vector<VkDescriptorSet>& globalsSets() noexcept { return globalsSets_; }
	[[nodiscard]] std::vector<VkDescriptorSet>& textureSets() noexcept { return textureSets_; }
	void releaseToStorage() noexcept { owns_ = false; }

private:
	void reset() noexcept {
		if (!owns_ || context_ == nullptr || context_->device == VK_NULL_HANDLE) return;
		if (pool_ != VK_NULL_HANDLE) vkDestroyDescriptorPool(context_->device, pool_, nullptr);
		pool_ = VK_NULL_HANDLE;
	}

	VulkanContext* context_ = nullptr;
	VkDescriptorPool pool_ = VK_NULL_HANDLE;
	std::vector<VkDescriptorSet> globalsSets_;
	std::vector<VkDescriptorSet> textureSets_;
	bool owns_ = true;
};

class OwnedPipelineBundle {
public:
	OwnedPipelineBundle(VulkanContext& context, VkPipelineLayout layout)
		: context_(&context), layout_(layout) {
		try {
			std::ifstream input(FLOWUI_STORAGE_TEST_COMPUTE_SPV, std::ios::binary | std::ios::ate);
			if (!input) throw std::runtime_error("failed to open the storage test compute shader");
			const std::streamoff end = input.tellg();
			if (end <= 0 || (end % static_cast<std::streamoff>(sizeof(uint32_t))) != 0) {
				throw std::runtime_error("storage test compute shader has an invalid SPIR-V size");
			}
			std::vector<uint32_t> code(static_cast<size_t>(end) / sizeof(uint32_t));
			input.seekg(0);
			input.read(reinterpret_cast<char*>(code.data()), end);
			if (!input) throw std::runtime_error("failed to read the storage test compute shader");

			VkShaderModuleCreateInfo moduleInfo{};
			moduleInfo.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
			moduleInfo.codeSize = static_cast<size_t>(end);
			moduleInfo.pCode = code.data();
			requireVk(vkCreateShaderModule(context_->device, &moduleInfo, nullptr, &shaderModule_),
				"vkCreateShaderModule(storage pipeline test)");

			constexpr std::array<uint32_t, 3> workgroupSizes{1u, 2u, 4u};
			for (size_t index = 0; index < pipelines_.size(); ++index) {
				VkSpecializationMapEntry mapEntry{};
				mapEntry.constantID = 0;
				mapEntry.offset = 0;
				mapEntry.size = sizeof(uint32_t);
				VkSpecializationInfo specialization{};
				specialization.mapEntryCount = 1;
				specialization.pMapEntries = &mapEntry;
				specialization.dataSize = sizeof(uint32_t);
				specialization.pData = &workgroupSizes[index];

				VkPipelineShaderStageCreateInfo stage{};
				stage.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
				stage.stage = VK_SHADER_STAGE_COMPUTE_BIT;
				stage.module = shaderModule_;
				stage.pName = "main";
				stage.pSpecializationInfo = &specialization;
				VkComputePipelineCreateInfo pipelineInfo{};
				pipelineInfo.sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO;
				pipelineInfo.stage = stage;
				pipelineInfo.layout = layout_;
				requireVk(vkCreateComputePipelines(
					context_->device, VK_NULL_HANDLE, 1, &pipelineInfo, nullptr, &pipelines_[index]),
					"vkCreateComputePipelines(storage pipeline test)");
			}
			vkDestroyShaderModule(context_->device, shaderModule_, nullptr);
			shaderModule_ = VK_NULL_HANDLE;
		} catch (...) {
			reset();
			throw;
		}
	}

	~OwnedPipelineBundle() { reset(); }

	OwnedPipelineBundle(const OwnedPipelineBundle&) = delete;
	OwnedPipelineBundle& operator=(const OwnedPipelineBundle&) = delete;

	[[nodiscard]] NativeRendererPipelineBundle native() const noexcept {
		return NativeRendererPipelineBundle{
			.pipelineLayout = nativeBits(layout_),
			.pipelines = {
				nativeBits(pipelines_[0]),
				nativeBits(pipelines_[1]),
				nativeBits(pipelines_[2]),
			},
		};
	}

	[[nodiscard]] native::VulkanPipelineGroup
	takeGroup(native::VulkanResourceOps& operations) noexcept {
		owns_ = false;
		return {context_->device, operations.domainIdentity(), operations.deviceEpoch(), layout_,
				pipelines_};
	}

	[[nodiscard]] bool distinct() const noexcept {
		return pipelines_[0] != VK_NULL_HANDLE && pipelines_[1] != VK_NULL_HANDLE &&
			pipelines_[2] != VK_NULL_HANDLE && pipelines_[0] != pipelines_[1] &&
			pipelines_[0] != pipelines_[2] && pipelines_[1] != pipelines_[2];
	}

	void releaseToStorage() noexcept { owns_ = false; }

private:
	void reset() noexcept {
		if (context_ == nullptr || context_->device == VK_NULL_HANDLE) return;
		if (owns_) {
			for (VkPipeline pipeline : pipelines_) {
				if (pipeline != VK_NULL_HANDLE) vkDestroyPipeline(context_->device, pipeline, nullptr);
			}
		}
		if (shaderModule_ != VK_NULL_HANDLE) {
			vkDestroyShaderModule(context_->device, shaderModule_, nullptr);
		}
		pipelines_.fill(VK_NULL_HANDLE);
		shaderModule_ = VK_NULL_HANDLE;
	}

	VulkanContext* context_ = nullptr;
	VkPipelineLayout layout_ = VK_NULL_HANDLE;
	VkShaderModule shaderModule_ = VK_NULL_HANDLE;
	std::array<VkPipeline, 3> pipelines_{};
	bool owns_ = true;
};

StorageConfig testConfig() {
	StorageConfig config{};
	config.initialPersistentCpuBytes = 512;
	config.initialStringBytes = 256;
	config.initialDecodeScratchBytes = 128;
	config.initialUploadStagingBytes = 256;
	config.transientBytesPerFramePerWindow = 128;
	config.transientBytesPerWorker = 64;
	config.initialInstanceBytesPerFrame = 256;
	config.cpuSoftBudgetBytes = 1024 * 1024;
	config.gpuSoftBudgetBytes = 64 * 1024 * 1024;
	config.expectedBlobs = 8;
	config.expectedBuffers = 8;
	config.expectedImages = 4;
	config.expectedImageViews = 4;
	config.expectedSamplers = 4;
	config.expectedTextureViews = 8;
	config.expectedWindows = 2;
	config.expectedBindingsPerWindow = 16;
	config.framesInFlight = 2;
	config.expectedWorkerCount = 2;
	config.growthFactor = 1.5f;
	config.allowRuntimeGrowth = true;
	return config;
}

WindowStorageDesc windowDesc(uint32_t framesInFlight = 2, uint32_t workers = 2) {
	WindowStorageDesc desc{};
	desc.framesInFlight = framesInFlight;
	desc.workerCount = workers;
	desc.initialTextureBindings = 8;
	desc.maxTextureBindings = 32;
	desc.transientBytesPerFrame = 64;
	desc.transientBytesPerWorker = 32;
	return desc;
}

bool hasCapability(const FlowStorageSystem& storage, StorageCapability capability) {
	return (storage.capabilities() & static_cast<uint64_t>(capability)) != 0;
}

void testVulkanResourceOperations(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	using FlowUi::detail::renderer::VulkanBufferPayload;
	using FlowUi::detail::renderer::VulkanImagePayload;
	using FlowUi::detail::renderer::VulkanImageViewPayload;
	using FlowUi::detail::renderer::VulkanResourceOps;
	using FlowUi::detail::renderer::VulkanSamplerPayload;
	static_assert(!std::is_copy_constructible_v<VulkanBufferPayload>);
	static_assert(!std::is_copy_constructible_v<VulkanImagePayload>);
	static_assert(!std::is_copy_constructible_v<VulkanImageViewPayload>);
	static_assert(!std::is_copy_constructible_v<VulkanSamplerPayload>);
	static_assert(std::is_nothrow_move_constructible_v<VulkanBufferPayload>);
	static_assert(std::is_nothrow_move_assignable_v<VulkanImagePayload>);
	VulkanResourceOps resourceOps(vulkan.context());
	const auto allocationCount = [&vulkan]() {
		VmaTotalStatistics statistics{};
		vmaCalculateStatistics(vulkan.context().allocator, &statistics);
		return statistics.total.statistics.allocationCount;
	};
	const auto initialAllocationCount = allocationCount();
	VulkanContext absentContext;
	VulkanResourceOps foreignOps(absentContext);
	FLOWUI_CHECK(!foreignOps.createBuffer(BufferDesc{.size = 64, .usage = BufferUsage::Vertex}));
	FLOWUI_CHECK(!resourceOps.createBuffer(BufferDesc{}));
	const BufferDesc bufferDesc{.size = 64,
								.usage = BufferUsage::Vertex,
								.memory = MemoryPreference::HostVisible,
								.access = AccessMode::CpuWrite,
								.persistentlyMapped = true};
	auto buffer = resourceOps.createBuffer(bufferDesc);
	FLOWUI_CHECK(buffer.has_value());
	FLOWUI_CHECK(allocationCount() == initialAllocationCount + 1);
	const auto bufferView = resourceOps.nativeView(*buffer);
	FLOWUI_CHECK(bufferView.buffer != VK_NULL_HANDLE);
	FLOWUI_CHECK(bufferView.size == bufferDesc.size);
	FLOWUI_CHECK(resourceOps.allocationFacts(*buffer).allocatedBytes >= bufferDesc.size);
	FLOWUI_CHECK(resourceOps.mappedBytes(*buffer).size() == bufferDesc.size);
	const std::array<std::byte, 4> sourceBytes{std::byte{1}, std::byte{2}, std::byte{3},
											   std::byte{4}};
	FLOWUI_CHECK(resourceOps.commitWrite(*buffer, 7, sourceBytes).has_value());
	FLOWUI_CHECK(std::equal(sourceBytes.begin(), sourceBytes.end(),
							resourceOps.mappedBytes(*buffer).begin() + 7));
	FLOWUI_CHECK(!resourceOps.commitWrite(*buffer, 63, sourceBytes));
	FLOWUI_CHECK(!resourceOps.flushWrite(*buffer, UINT64_MAX, 1));
	FLOWUI_CHECK(!foreignOps.flushWrite(bufferView, 0, 1));
	auto replacedBuffer = resourceOps.createBuffer(bufferDesc);
	FLOWUI_CHECK(replacedBuffer.has_value());
	FLOWUI_CHECK(allocationCount() == initialAllocationCount + 2);
	VulkanBufferPayload movedBuffer(std::move(*replacedBuffer));
	movedBuffer = std::move(*buffer);
	FLOWUI_CHECK(allocationCount() == initialAllocationCount + 1);
	FLOWUI_CHECK(resourceOps.nativeView(*buffer).buffer == VK_NULL_HANDLE);
	FLOWUI_CHECK(resourceOps.nativeView(movedBuffer).buffer == bufferView.buffer);
	FLOWUI_CHECK(resourceOps.flushWrite(bufferView, 7, sourceBytes.size()).has_value());
	resourceOps.destroy(movedBuffer);
	resourceOps.destroy(movedBuffer);
	FLOWUI_CHECK(resourceOps.nativeView(movedBuffer).buffer == VK_NULL_HANDLE);
	FLOWUI_CHECK(allocationCount() == initialAllocationCount);
	{
		auto scopedCandidate = resourceOps.createBuffer(bufferDesc);
		FLOWUI_CHECK(scopedCandidate.has_value());
		FLOWUI_CHECK(allocationCount() == initialAllocationCount + 1);
	}
	FLOWUI_CHECK(allocationCount() == initialAllocationCount);

	FLOWUI_CHECK(
		!resourceOps.createImage(ImageDesc{.width = 1, .height = 1, .mipLevels = UINT32_MAX}));
	FLOWUI_CHECK(!resourceOps.createImage(
		ImageDesc{.width = UINT32_MAX, .height = UINT32_MAX, .layers = UINT32_MAX}));
	const ImageDesc imageDesc{
		.width = 8, .height = 8, .usage = ImageUsage::Sampled | ImageUsage::ColorAttachment};
	auto image = resourceOps.createImage(imageDesc);
	FLOWUI_CHECK(image.has_value());
	FLOWUI_CHECK(resourceOps.nativeView(*image).image != VK_NULL_HANDLE);
	FLOWUI_CHECK(foreignOps.nativeView(*image).image == VK_NULL_HANDLE);
	FLOWUI_CHECK(resourceOps.allocationFacts(*image).allocatedBytes >= 8 * 8 * 4);
	FLOWUI_CHECK(
		!resourceOps.createImageView(*image, imageDesc, ImageViewDesc{.mipLevelCount = 2}));
	auto imageView = resourceOps.createImageView(*image, imageDesc, ImageViewDesc{});
	FLOWUI_CHECK(imageView.has_value());
	const VkImageView nativeImageView = resourceOps.nativeView(*imageView);
	VulkanImageViewPayload movedView(std::move(*imageView));
	FLOWUI_CHECK(resourceOps.nativeView(*imageView) == VK_NULL_HANDLE);
	FLOWUI_CHECK(resourceOps.nativeView(movedView) == nativeImageView);
	resourceOps.destroy(movedView);
	resourceOps.destroy(*image);
	FLOWUI_CHECK(resourceOps.nativeView(*image).image == VK_NULL_HANDLE);
	FLOWUI_CHECK(allocationCount() == initialAllocationCount);

	FLOWUI_CHECK(
		!resourceOps.createSampler(SamplerDesc{.minLod = std::numeric_limits<float>::quiet_NaN()}));
	auto sampler = resourceOps.createSampler(SamplerDesc{});
	FLOWUI_CHECK(sampler.has_value());
	const VkSampler nativeSampler = resourceOps.nativeView(*sampler);
	VulkanSamplerPayload movedSampler(std::move(*sampler));
	FLOWUI_CHECK(resourceOps.nativeView(*sampler) == VK_NULL_HANDLE);
	FLOWUI_CHECK(resourceOps.nativeView(movedSampler) == nativeSampler);
	resourceOps.destroy(movedSampler);

	// Exercise the actual storage policy with borrowed operations, including table relocation.
	FlowStorageSystem storage(resourceOps);
	StorageConfig storageConfig;
	storageConfig.expectedBuffers = 1;
	storage.initialize(storageConfig);
	std::vector<BufferHandle> handles;
	handles.reserve(24);
	for (std::uint32_t bufferIndex = 0; bufferIndex < 24; ++bufferIndex)
		handles.emplace_back(storage.createBuffer(bufferDesc));
	for (const BufferHandle handle : handles) {
		FLOWUI_CHECK(storage.nativeBuffer(handle).nativeBuffer != 0);
		storage.releaseBuffer(handle);
	}
	storage.collect();
	for (const BufferHandle handle : handles)
		FLOWUI_CHECK(
			!storage.validateHandle(ResourceKind::GpuBuffer, handle.index, handle.generation));
	FLOWUI_CHECK(allocationCount() == initialAllocationCount);
}

void testInitialization(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	StorageConfig invalid = testConfig();
	invalid.growthFactor = 1.0f;
	{
		FlowStorageSystem storage(vulkan.resourceOps());
		FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
		vulkan.configureStorage(storage);
		FLOWUI_CHECK_THROWS(storage.initialize(invalid));
	}

	FlowStorageSystem storage(vulkan.resourceOps());

	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	const StorageConfig config = testConfig();
	storage.initialize(config);
	FLOWUI_CHECK(storage.interfaceVersion() == currentStorageInterfaceVersion);
	FLOWUI_CHECK(storage.interfaceVersion() == FlowStorageSystem::interfaceVersionValue);
	FLOWUI_CHECK(storage.capabilities() == FlowStorageSystem::supportedCapabilities);
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::WindowScopes));
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::WorkerArenas));
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::GenerationalHandles));
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::PersistentRecords));
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::DirectMappedWrites));
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::HostScratchBufferWrites));
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::FrameReadLeases));
	FLOWUI_CHECK_THROWS(storage.initialize(config));
	FLOWUI_CHECK(vulkan.shutdownStorage(storage));
	FLOWUI_CHECK(vulkan.shutdownStorage(storage));
	FLOWUI_CHECK_THROWS(storage.initialize(config));
}

/** Native test setup only: production storage knows no descriptor/layout/pipeline schemas. */
class NativeTestResources {
public:
	NativeTestResources(FlowStorageSystem& storage, native::VulkanResourceOps& operations)
		: storage_(storage), operations_(operations) {}
	[[nodiscard]] auto publishLayout(const RendererLayoutKey& key, OwnedRendererLayout& candidate,
									 uint32_t name = 0) {
		auto owned = candidate.takeGroup(operations_);
		auto result = cache_.publishLayout(storage_, key, std::move(owned), name);
		FLOWUI_CHECK(result.ownershipTransferred ? !owned.valid() : owned.valid());
		return result;
	}
	[[nodiscard]] auto acquireLayout(const RendererLayoutKey& key) {
		return cache_.acquireLayout(storage_, key);
	}
	[[nodiscard]] NativeRendererLayout layout(RendererLayoutHandle handle) const noexcept {
		const auto* group = storage_.nativeGroup(handle);
		return group ? NativeRendererLayout{group->globalsSetLayout, group->texturesSetLayout,
											group->pipelineLayout}
					 : NativeRendererLayout{};
	}
	[[nodiscard]] auto publishPipelines(const RendererPipelineKey& key,
										OwnedPipelineBundle& candidate, uint32_t name = 0) {
		auto owned = candidate.takeGroup(operations_);
		auto result = cache_.publishPipelines(storage_, key, std::move(owned), name);
		FLOWUI_CHECK(result.ownershipTransferred ? !owned.valid() : owned.valid());
		return result;
	}
	[[nodiscard]] auto acquirePipelines(const RendererPipelineKey& key) {
		return cache_.acquirePipelines(storage_, key);
	}
	[[nodiscard]] NativeRendererPipelineBundle
	pipelines(RendererPipelineBundleHandle handle) const noexcept {
		const auto* group = storage_.nativeGroup(handle);
		return group ? NativeRendererPipelineBundle{group->pipelineLayout, group->pipelines}
					 : NativeRendererPipelineBundle{};
	}
	[[nodiscard]] WindowDescriptorBundleHandle adoptBindings(const WindowDescriptorBundleDesc& desc,
															 OwnedDescriptorPool& candidate) {
		auto owned = candidate.takeGroup(operations_);
		const std::array dependencies{FlowUi::detail::storage::useOf(desc.layout)};
		const auto group = FlowUi::test::requireValue(
			storage_.adoptNativeGroup(std::move(owned), dependencies, desc.window));
		try {
			const auto handle =
				storage_.createRendererBinding({.window = desc.window,
												.owner = FlowUi::detail::storage::useOf(group),
												.framesInFlight = desc.framesInFlight,
												.bindingCapacity = desc.descriptorCapacity});
			entries_.emplace_back(BindingEntry{handle, group, desc.descriptorCapacity});
			storage_.releaseNativeGroup(group);
			return handle;
		} catch (...) {
			storage_.releaseNativeGroup(group);
			throw;
		}
	}
	[[nodiscard]] NativeWindowDescriptorBundle bindings(WindowDescriptorBundleHandle handle) const {
		if (!storage_.validateHandle(ResourceKind::RendererBinding, handle.index,
									 handle.generation))
			return {};
		const auto found =
			std::find_if(entries_.begin(), entries_.end(),
						 [handle](const auto& entry) { return entry.handle == handle; });
		if (found == entries_.end())
			return {};
		const auto* group = storage_.nativeGroup(found->owner);
		return group ? NativeWindowDescriptorBundle{group->descriptorPool, group->globalsSets,
													group->textureSets, found->capacity}
					 : NativeWindowDescriptorBundle{};
	}

private:
	struct BindingEntry {
		WindowDescriptorBundleHandle handle;
		FlowUi::detail::storage::NativeObjectGroupHandle<native::VulkanBindingGroup> owner;
		uint32_t capacity;
	};
	std::vector<BindingEntry> entries_;
	native::VulkanRendererResourceCache cache_;
	FlowStorageSystem& storage_;
	native::VulkanResourceOps& operations_;
};

void testPersistentStringsAndBlobs(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::ManagerRecords));
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::ManagerFrameSnapshots));
	storage.registerWindow(7u, windowDesc());

	storage.setBudget(128u, 64u * 1024u * 1024u);
	const AllocationTag tag{
		.memoryClass = MemoryClass::WindowPersistent,
		.resourceKind = ResourceKind::RendererObject,
		.window = 7u,
		.frameSlot = FlowUi::detail::storage::InvalidFrameSlot,
		.debugName = 0,
	};
	const auto block = storage.allocatePersistent(64, 64, tag);
	FLOWUI_CHECK(block);
	FLOWUI_CHECK(block.size == 64);
	FLOWUI_CHECK(reinterpret_cast<uintptr_t>(block.data) % 64u == 0);
	FLOWUI_CHECK(block.tag.window == 7u);
	FLOWUI_CHECK(block.tag.memoryClass == MemoryClass::WindowPersistent);
	std::memset(block.data, 0xa5, block.size);
	auto wrongData = block;
	wrongData.data = static_cast<std::byte*>(wrongData.data) + 1;
	storage.releasePersistent(wrongData);
	auto wrongTag = block;
	wrongTag.tag.resourceKind = ResourceKind::GpuBuffer;
	storage.releasePersistent(wrongTag);
	const auto forgedReleaseProbe = storage.allocatePersistent(64, 64, tag);
	FLOWUI_CHECK(forgedReleaseProbe.data != block.data);
	FLOWUI_CHECK(std::all_of(
		static_cast<const std::byte*>(block.data),
		static_cast<const std::byte*>(block.data) + block.size,
		[](std::byte value) { return value == std::byte{0xa5}; }));
	storage.releasePersistent(forgedReleaseProbe);
	FLOWUI_CHECK_THROWS(storage.allocatePersistent(65, alignof(std::max_align_t), tag));
	storage.releasePersistent(block);
	storage.releasePersistent(block);
	FLOWUI_CHECK_THROWS(storage.allocatePersistent(8, 3, tag));
	storage.setBudget(1024u * 1024u, 64u * 1024u * 1024u);

	const auto firstString = storage.intern("shared renderer layout");
	const auto sameString = storage.intern("shared renderer layout");
	FLOWUI_CHECK(firstString != 0);
	FLOWUI_CHECK(firstString == sameString);
	FLOWUI_CHECK(storage.string(firstString) == "shared renderer layout");
	FLOWUI_CHECK(storage.string(999999u).empty());

	const std::array bytes{
		std::byte{0x10}, std::byte{0x20}, std::byte{0x30}, std::byte{0x40},
	};
	const BlobHandle firstBlob = storage.createBlob(bytes, firstString);
	FLOWUI_CHECK(firstBlob);
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::CpuBlob, firstBlob.index, firstBlob.generation));
	const auto read = storage.readBlob(firstBlob);
	FLOWUI_CHECK(read.size() == bytes.size());
	FLOWUI_CHECK(std::equal(read.begin(), read.end(), bytes.begin(), bytes.end()));

	storage.releaseBlob(firstBlob, 0);
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::CpuBlob, firstBlob.index, firstBlob.generation));
	FLOWUI_CHECK(storage.readBlob(firstBlob).empty());
	const BlobHandle secondBlob = storage.createBlob(bytes, firstString);
	FLOWUI_CHECK(secondBlob.index == firstBlob.index);
	FLOWUI_CHECK(secondBlob.generation != firstBlob.generation);
	storage.releaseBlob(secondBlob, 0);
	storage.collect();

	storage.unregisterWindow(7u, 0);
}

void testFrameArenasAndCompletion(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	storage.registerWindow(11u, windowDesc(2, 2));

	const auto frame = storage.beginFrame(11u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	FLOWUI_CHECK(frame);
	const auto transient = storage.frameArena(frame, MemoryClass::FrameTransient);
	auto first = transient.allocateArray<std::byte>(48);
	FLOWUI_CHECK(first.size() == 48);
	std::fill(first.begin(), first.end(), std::byte{0x5a});
	auto overflow = transient.allocateArray<std::byte>(128);
	FLOWUI_CHECK(overflow.size() == 128);
	FLOWUI_CHECK(std::all_of(first.begin(), first.end(), [](std::byte value) {
		return value == std::byte{0x5a};
	}));

	const auto worker0 = storage.workerArena(frame, 0);
	const auto worker1 = storage.workerArena(frame, 1);
	auto worker0Bytes = worker0.allocateArray<uint64_t>(4);
	auto worker1Bytes = worker1.allocateArray<uint64_t>(4);
	FLOWUI_CHECK(!worker0Bytes.empty());
	FLOWUI_CHECK(!worker1Bytes.empty());
	FLOWUI_CHECK(worker0Bytes.data() != worker1Bytes.data());
	FLOWUI_CHECK_THROWS(storage.workerArena(frame, 2));

	const auto lease = storage.sealFrame(frame);
	FLOWUI_CHECK(lease);
	FLOWUI_CHECK(lease.valid());
	FLOWUI_CHECK(storage.readView(lease).valid());
	FLOWUI_CHECK(storage.windowBindingView(lease).valid());
	FLOWUI_CHECK_THROWS(storage.frameArena(frame, MemoryClass::FrameTransient));
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(transient.allocate(1) == nullptr);
	FLOWUI_CHECK(worker0.allocate(1) == nullptr);
#endif

	const auto submission = storage.noteSubmission(lease);
	FLOWUI_CHECK(submission);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(!lease.valid());
#endif
	FLOWUI_CHECK_THROWS(storage.beginFrame(11u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 2}));
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
	FLOWUI_CHECK(storage.completedSerial() == submission.serial);
	FLOWUI_CHECK_THROWS(storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission)));

	const auto reused = storage.beginFrame(11u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 3});
	FLOWUI_CHECK(reused.epoch != frame.epoch);
	FLOWUI_CHECK_THROWS(storage.unregisterWindow(11u, 0));
	storage.cancelFrame(reused);
	storage.unregisterWindow(11u, 0);
}

void testMultiWindowProgress(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	storage.registerWindow(21u, windowDesc(1, 1));
	storage.registerWindow(22u, windowDesc(1, 1));

	const auto frameA = storage.beginFrame(21u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 10});
	const auto frameB = storage.beginFrame(22u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 90});
	const auto leaseA = storage.sealFrame(frameA);
	const auto leaseB = storage.sealFrame(frameB);
	FLOWUI_CHECK(leaseA.frame.window != leaseB.frame.window);
	FLOWUI_CHECK(storage.readView(leaseA).epoch == frameA.epoch);
	FLOWUI_CHECK(storage.readView(leaseB).epoch == frameB.epoch);

	const auto submissionA = storage.noteSubmission(leaseA);
	const auto submissionB = storage.noteSubmission(leaseB);
	FLOWUI_CHECK(submissionB.serial == submissionA.serial + 1u);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(!leaseA.valid());
	FLOWUI_CHECK(!leaseB.valid());
#endif
	FLOWUI_CHECK_THROWS(storage.beginFrame(22u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 91}));

	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submissionB));
	FLOWUI_CHECK(storage.completedSerial() < submissionB.serial);
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submissionA));
	FLOWUI_CHECK(storage.completedSerial() == submissionB.serial);

	const auto nextB = storage.beginFrame(22u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 92});
	storage.cancelFrame(nextB);
	storage.unregisterWindow(21u, submissionA.serial);
	storage.unregisterWindow(22u, submissionB.serial);
}

void testMappedWriteModes(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	StorageConfig config = testConfig();
	config.defaultBufferWriteMode = BufferWriteMode::HostScratchThenCopy;
	storage.initialize(config);
	storage.registerWindow(31u, windowDesc(1, 1));

	storage.setBudget(1024u * 1024u, 32u);
	BufferDesc desc{};
	desc.size = 64;
	desc.usage = BufferUsage::Storage | BufferUsage::TransferDestination;
	desc.memory = MemoryPreference::HostVisible;
	desc.sharing = ResourceSharing::WindowLocal;
	desc.access = AccessMode::CpuWrite;
	desc.persistentlyMapped = true;
	desc.window = 31u;
	FLOWUI_CHECK_THROWS(storage.createBuffer(desc));
	storage.setBudget(1024u * 1024u, 64u * 1024u * 1024u);

	const BufferHandle buffer = storage.createBuffer(desc);
	FLOWUI_CHECK(buffer);
	const auto native = storage.nativeBuffer(buffer);
	FLOWUI_CHECK(native.nativeBuffer != 0);
	FLOWUI_CHECK(native.size == desc.size);

	const auto frame = storage.beginFrame(31u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	auto direct = storage.beginBufferWrite(frame, buffer, 0, 16, BufferWriteMode::DirectMapped);
	FLOWUI_CHECK(direct);
	FLOWUI_CHECK(direct.mode == BufferWriteMode::DirectMapped);
	std::fill_n(direct.data, 16, std::byte{0x11});
	FLOWUI_CHECK_THROWS(storage.beginBufferWrite(frame, buffer, 8, 8, BufferWriteMode::DirectMapped));
	storage.commitBufferWrite(frame, direct, 16);
	FLOWUI_CHECK_THROWS(storage.commitBufferWrite(frame, direct, 16));
	auto verifyDirect = storage.beginBufferWrite(frame, buffer, 0, 16, BufferWriteMode::DirectMapped);
	FLOWUI_CHECK(std::all_of(verifyDirect.data, verifyDirect.data + 16, [](std::byte value) {
		return value == std::byte{0x11};
	}));
	storage.commitBufferWrite(frame, verifyDirect, 0);

	auto scratch = storage.beginBufferWrite(frame, buffer, 16, 16, BufferWriteMode::HostScratchThenCopy);
	FLOWUI_CHECK(scratch);
	FLOWUI_CHECK(scratch.mode == BufferWriteMode::HostScratchThenCopy);
	std::fill_n(scratch.data, 16, std::byte{0x22});
	storage.commitBufferWrite(frame, scratch, 16);
	auto verifyScratch = storage.beginBufferWrite(frame, buffer, 16, 16, BufferWriteMode::DirectMapped);
	FLOWUI_CHECK(std::all_of(verifyScratch.data, verifyScratch.data + 16, [](std::byte value) {
		return value == std::byte{0x22};
	}));
	storage.commitBufferWrite(frame, verifyScratch, 0);
	auto configuredDefault = storage.beginBufferWrite(frame, buffer, 48, 8, BufferWriteMode::Default);
	FLOWUI_CHECK(configuredDefault.mode == BufferWriteMode::HostScratchThenCopy);
	std::fill_n(configuredDefault.data, 8, std::byte{0x4d});
	storage.commitBufferWrite(frame, configuredDefault, 8);

	const std::array tail{
		std::byte{0x31}, std::byte{0x32}, std::byte{0x33}, std::byte{0x34},
	};
	storage.writeBuffer(frame, buffer, 32, tail);

	auto pending = storage.beginBufferWrite(frame, buffer, 40, 8, BufferWriteMode::DirectMapped);
	FLOWUI_CHECK_THROWS(storage.sealFrame(frame));
	std::fill_n(pending.data, 8, std::byte{0x44});
	storage.commitBufferWrite(frame, pending, 8);
	const auto lease = storage.sealFrame(frame);
	const auto submission = storage.noteSubmission(lease);
	storage.releaseBuffer(buffer, submission.serial);
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	FLOWUI_CHECK(storage.nativeBuffer(buffer).nativeBuffer == 0);
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	storage.unregisterWindow(31u, submission.serial);
}

void testNativeImageViewAndSamplerQueries(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());

	ImageDesc imageDesc{};
	imageDesc.format = PixelFormat::Rgba8Unorm;
	imageDesc.usage = ImageUsage::Sampled;
	imageDesc.memory = MemoryPreference::DeviceLocal;
	const ImageHandle image = storage.createImage(imageDesc);
	const ImageViewHandle view = storage.createImageView(image, ImageViewDesc{});
	const SamplerHandle sampler = storage.acquireSampler(SamplerDesc{});

	const NativeImageViewInfo nativeView = storage.nativeImageView(view);
	FLOWUI_CHECK(nativeView.nativeImageView != 0);
	FLOWUI_CHECK(nativeView.image == image);
	FLOWUI_CHECK(storage.nativeSampler(sampler).nativeSampler != 0);

	FLOWUI_CHECK(storage.nativeImageView(ImageViewHandle{view.index, view.generation + 1u}).nativeImageView == 0);
	FLOWUI_CHECK(storage.nativeSampler(SamplerHandle{sampler.index, sampler.generation + 1u}).nativeSampler == 0);

	storage.releaseImageView(view, 0);
	storage.releaseSampler(sampler, 0);
	FLOWUI_CHECK(storage.nativeImageView(view).nativeImageView == 0);
	FLOWUI_CHECK(storage.nativeSampler(sampler).nativeSampler == 0);
	storage.releaseImage(image, 0);
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::ImageView, view.index, view.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::Sampler, sampler.index, sampler.generation));
}

void testSharedUiByteResourceLifecycle(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	SharedUiByteResources resources{};
	initSharedUiByteResources(storage, resources);
	storage.flushUploads();

	FLOWUI_CHECK(resources.quadBuffer);
	FLOWUI_CHECK(resources.placeholderFontImage);
	FLOWUI_CHECK(resources.placeholderFontView);
	FLOWUI_CHECK(resources.placeholderUiImage);
	FLOWUI_CHECK(resources.placeholderUiView);
	FLOWUI_CHECK(resources.linearSampler);
	FLOWUI_CHECK(resources.missing_texture_sampler);
	FLOWUI_CHECK(resources.nativeQuadBuffer != VK_NULL_HANDLE);
	FLOWUI_CHECK(resources.nativePlaceholderFontView != VK_NULL_HANDLE);
	FLOWUI_CHECK(resources.nativePlaceholderUiView != VK_NULL_HANDLE);
	FLOWUI_CHECK(resources.nativeLinearSampler != VK_NULL_HANDLE);
	const auto missing_texture = storage.nativeImage(resources.placeholderUiImage);
	FLOWUI_CHECK(missing_texture.width == 2);
	FLOWUI_CHECK(missing_texture.height == 2);
	FLOWUI_CHECK(missing_texture.format == PixelFormat::Rgba8Srgb);
	const auto font_placeholder = storage.nativeImage(resources.placeholderFontImage);
	FLOWUI_CHECK(font_placeholder.width == 1);
	FLOWUI_CHECK(font_placeholder.height == 1);
	FLOWUI_CHECK(storage.nativeSampler(resources.missing_texture_sampler).nativeSampler != 0);
	FLOWUI_CHECK(resources.missing_texture_sampler != resources.linearSampler);

	const BufferHandle quad = resources.quadBuffer;
	const ImageHandle fontImage = resources.placeholderFontImage;
	const ImageViewHandle fontView = resources.placeholderFontView;
	const SamplerHandle sampler = resources.linearSampler;
	const ImageHandle missing_texture_image = resources.placeholderUiImage;
	const ImageViewHandle missing_texture_view = resources.placeholderUiView;
	const SamplerHandle missing_texture_sampler = resources.missing_texture_sampler;
	destroySharedUiByteResources(storage, resources);
	storage.collect();
	FLOWUI_CHECK(!resources.quadBuffer);
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, quad.index, quad.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuImage, fontImage.index, fontImage.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::ImageView, fontView.index, fontView.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::Sampler, sampler.index, sampler.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuImage, missing_texture_image.index,
										missing_texture_image.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::ImageView, missing_texture_view.index,
										missing_texture_view.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::Sampler, missing_texture_sampler.index,
										missing_texture_sampler.generation));
}

BufferDesc trackedBufferDesc(FlowUi::detail::storage::WindowId window) {
	BufferDesc desc{};
	desc.size = 64;
	desc.usage = BufferUsage::Storage;
	desc.memory = MemoryPreference::HostVisible;
	desc.sharing = ResourceSharing::WindowLocal;
	desc.access = AccessMode::CpuWrite;
	desc.persistentlyMapped = true;
	desc.window = window;
	return desc;
}

void testFrameHeldResourceLifetimes(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	storage.registerWindow(51u, windowDesc(1, 1));

	const BufferDesc desc = trackedBufferDesc(51u);
	const BufferHandle cancelled = storage.createBuffer(desc);
	const auto cancelFrame = storage.beginFrame(51u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const std::array duplicateCancelUses{
		ResourceUse{ResourceKind::GpuBuffer, cancelled.packed()},
		ResourceUse{ResourceKind::GpuBuffer, cancelled.packed()},
	};
	storage.trackUses(cancelFrame, duplicateCancelUses);
	storage.releaseBuffer(cancelled, 0);
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, cancelled.index, cancelled.generation));
	storage.cancelFrame(cancelFrame);
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, cancelled.index, cancelled.generation));
	storage.collect();

	const BufferHandle recycledAfterCancel = storage.createBuffer(desc);
	FLOWUI_CHECK(recycledAfterCancel.index == cancelled.index);
	FLOWUI_CHECK(recycledAfterCancel.generation != cancelled.generation);
	storage.releaseBuffer(recycledAfterCancel, 0);
	storage.collect();

	const BufferHandle submitted = storage.createBuffer(desc);
	const auto submitFrame = storage.beginFrame(51u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 2});
	const std::array duplicateSubmitUses{
		ResourceUse{ResourceKind::GpuBuffer, submitted.packed()},
		ResourceUse{ResourceKind::GpuBuffer, submitted.packed()},
	};
	storage.trackUses(submitFrame, duplicateSubmitUses);
	storage.releaseBuffer(submitted, 0);
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::GpuBuffer, submitted.index, submitted.generation));
	const auto submission = storage.noteSubmission(storage.sealFrame(submitFrame));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, submitted.index, submitted.generation));
	storage.collect();

	const BufferHandle whileInFlight = storage.createBuffer(desc);
	FLOWUI_CHECK(whileInFlight.index != submitted.index);
	storage.releaseBuffer(whileInFlight, 0);
	storage.collect();

	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
	FLOWUI_CHECK_THROWS(storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission)));
	storage.collect();
	const BufferHandle recycledAfterSubmission = storage.createBuffer(desc);
	FLOWUI_CHECK(recycledAfterSubmission.index == submitted.index);
	FLOWUI_CHECK(recycledAfterSubmission.generation != submitted.generation);
	storage.releaseBuffer(recycledAfterSubmission, 0);
	storage.collect();
	storage.unregisterWindow(51u, submission.serial);
}

void testConcurrentNonOverlappingWrites(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	storage.registerWindow(52u, windowDesc(2, 1));
	const BufferHandle buffer = storage.createBuffer(trackedBufferDesc(52u));
	const std::array frames{
		storage.beginFrame(52u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1}),
		storage.beginFrame(52u, FrameStorageDesc{.frameSlot = 1, .frameNumber = 1}),
	};
	std::barrier synchronizationPoint(2);
	std::array<std::exception_ptr, 2> errors{};
	std::array<std::jthread, 2> workers;
	for (size_t index = 0; index < workers.size(); ++index) {
		workers[index] = std::jthread([&, index] {
			BufferWriteView write{};
			synchronizationPoint.arrive_and_wait();
			try {
				write = storage.beginBufferWrite(
					frames[index], buffer, index * 16u, 16, BufferWriteMode::DirectMapped);
			} catch (...) {
				errors[index] = std::current_exception();
			}
			synchronizationPoint.arrive_and_wait();
			if (write) {
				std::fill_n(write.data, 16, index == 0 ? std::byte{0x31} : std::byte{0x72});
			}
			synchronizationPoint.arrive_and_wait();
			if (write) {
				try {
					storage.commitBufferWrite(frames[index], write, 16);
				} catch (...) {
					errors[index] = std::current_exception();
				}
			}
		});
	}
	for (auto& worker : workers) worker.join();
	for (const auto& error : errors) {
		if (error) std::rethrow_exception(error);
	}

	const auto submission0 = storage.noteSubmission(storage.sealFrame(frames[0]));
	const auto submission1 = storage.noteSubmission(storage.sealFrame(frames[1]));
	storage.releaseBuffer(buffer, submission1.serial);
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission1));
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission0));
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuBuffer, buffer.index, buffer.generation));
	storage.unregisterWindow(52u, submission1.serial);
}

void testTextureBindingProtocol(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());

	ImageDesc imageDesc{};
	imageDesc.width = 1;
	imageDesc.height = 1;
	imageDesc.format = PixelFormat::Rgba8Unorm;
	imageDesc.usage = ImageUsage::Sampled;
	imageDesc.memory = MemoryPreference::DeviceLocal;
	const ImageHandle image = storage.createImage(imageDesc);
	const auto imageView = storage.createImageView(image, ImageViewDesc{});
	const SamplerHandle sampler = storage.acquireSampler(SamplerDesc{});
	const TextureViewDesc textureDesc{
		.imageView = imageView,
		.sampler = sampler,
		.sourceWidth = 1,
		.sourceHeight = 1,
	};
	auto publish = [&](std::string_view name) {
		return storage.publishTexture(ResourceKey{
			.domain = ResourceDomain::Image,
			.name = storage.intern(name),
			.window = 0,
		}, textureDesc, nullptr);
	};

	const ResourceKey oldFallbackKey{
		.domain = ResourceDomain::Image,
		.name = storage.intern("test fallback old"),
		.window = 0,
	};
	const TextureHandle oldFallback = storage.publishTexture(oldFallbackKey, textureDesc, nullptr);
	const TextureHandle texture = publish("test texture one");
	const TextureHandle capacityTexture = publish("test texture capacity");
	const TextureHandle newFallback = publish("test fallback new");
	storage.setFallbackTexture(oldFallback);
	storage.releaseImageView(imageView, 0);
	storage.releaseSampler(sampler, 0);
	storage.releaseImage(image, 0);

	FLOWUI_CHECK(storage.removeTexture(oldFallbackKey, 0));
	FLOWUI_CHECK(!storage.findTexture(oldFallbackKey));
	FLOWUI_CHECK(!storage.removeTexture(oldFallbackKey, 0));

	WindowStorageDesc desc = windowDesc(1, 1);
	desc.initialTextureBindings = 1;
	desc.maxTextureBindings = 2;
	storage.registerWindow(61u, desc);

	const auto frame = storage.beginFrame(61u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const TextureHandle invalidTexture{999999u, 17u};
	const auto invalidResolved = storage.resolveTexture(frame, invalidTexture);
	FLOWUI_CHECK(invalidResolved.descriptorIndex == 0);
	FLOWUI_CHECK(invalidResolved.state == ResourceState::Ready);
	FLOWUI_CHECK(invalidResolved.nativeImageView != 0);
	FLOWUI_CHECK(invalidResolved.nativeSampler != 0);

	const std::array requested{texture, invalidTexture, texture};
	const auto prepared = storage.prepareTextureBindings(frame, requested);
	FLOWUI_CHECK(prepared.epoch == frame.epoch);
	FLOWUI_CHECK(prepared.requiredDescriptorCapacity == 2);
	FLOWUI_CHECK(prepared.dirtyBindings.size() == 2);
	std::vector<DescriptorWriteRecord> applied(
		prepared.dirtyBindings.begin(), prepared.dirtyBindings.end());
	FLOWUI_CHECK(std::any_of(applied.begin(), applied.end(), [](const auto& write) {
		return write.descriptorIndex == 0;
	}));
	FLOWUI_CHECK(std::any_of(applied.begin(), applied.end(), [](const auto& write) {
		return write.descriptorIndex == 1;
	}));
	auto mismatched = applied;
	++mismatched.front().bindingRevision;
	FLOWUI_CHECK_THROWS(storage.acknowledgeTextureBindings(frame, mismatched));
	storage.acknowledgeTextureBindings(frame, applied);
	const auto alreadyApplied = storage.prepareTextureBindings(frame, requested);
	FLOWUI_CHECK(alreadyApplied.dirtyBindings.empty());

	const auto lease = storage.sealFrame(frame);
	const auto bindings = storage.windowBindingView(lease);
	const auto* textureBinding = bindings.binding(texture);
	FLOWUI_CHECK(textureBinding != nullptr);
	FLOWUI_CHECK(textureBinding->descriptorIndex == 1);
	const auto submission = storage.noteSubmission(lease);

	storage.setFallbackTexture(newFallback);
	FLOWUI_CHECK(!storage.validateHandle(
		ResourceKind::TextureView, oldFallback.index, oldFallback.generation));
	storage.collect();
	const TextureHandle allocatedWhileInFlight = publish("test texture while fallback in flight");
	FLOWUI_CHECK(allocatedWhileInFlight.index != oldFallback.index);

	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
	FLOWUI_CHECK_THROWS(storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission)));
	storage.collect();
	const TextureHandle recycledFallbackSlot = publish("test texture after fallback completion");
	FLOWUI_CHECK(recycledFallbackSlot.index == oldFallback.index);
	FLOWUI_CHECK(recycledFallbackSlot.generation != oldFallback.generation);

	storage.resetTextureBindings(61u, 0);
	const auto nextFrame = storage.beginFrame(61u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 2});
	const std::array nextRequested{texture};
	const auto afterReset = storage.prepareTextureBindings(nextFrame, nextRequested);
	FLOWUI_CHECK(afterReset.dirtyBindings.size() == 2);
	FLOWUI_CHECK(afterReset.requiredDescriptorCapacity == 2);
	std::vector<DescriptorWriteRecord> resetWrites(
		afterReset.dirtyBindings.begin(), afterReset.dirtyBindings.end());
	storage.acknowledgeTextureBindings(nextFrame, resetWrites);
	FLOWUI_CHECK_THROWS(storage.resetTextureBindings(61u, 0));
	const std::array overCapacity{capacityTexture};
	FLOWUI_CHECK_THROWS(storage.prepareTextureBindings(nextFrame, overCapacity));
	const auto preservedAfterFailure = storage.prepareTextureBindings(nextFrame, nextRequested);
	FLOWUI_CHECK(preservedAfterFailure.binding(texture) != nullptr);
	FLOWUI_CHECK(preservedAfterFailure.binding(texture)->descriptorIndex == 1u);
	storage.cancelFrame(nextFrame);
	storage.resetTextureBindings(61u, 0);
	storage.unregisterWindow(61u, submission.serial);
}

void test_viewport_binding_replacement_across_frames(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	const SamplerHandle sampler = storage.acquireSampler(SamplerDesc{});
	auto create_texture = [&](uint32_t extent) {
		const ImageHandle image = storage.createImage(ImageDesc{
			.width = extent,
			.height = extent,
			.format = PixelFormat::Rgba8Unorm,
			.usage = ImageUsage::Sampled | ImageUsage::ColorAttachment,
			.memory = MemoryPreference::DeviceLocal,
		});
		const ImageViewHandle image_view = storage.createImageView(image, ImageViewDesc{});
		const TextureHandle texture = storage.createAnonymousTexture(TextureViewDesc{
			.imageView = image_view,
			.sampler = sampler,
			.sourceWidth = static_cast<int32_t>(extent),
			.sourceHeight = static_cast<int32_t>(extent),
		});
		const VkImageView native_view = storage.nativeImageView(image_view).nativeImageView;
		storage.releaseImageView(image_view);
		storage.releaseImage(image);
		return std::pair{texture, native_view};
	};
	const auto fallback = create_texture(1u);
	storage.setFallbackTexture(fallback.first);
	constexpr std::array<FlowUi::WindowId, 2> windows{71u, 72u};
	for (const auto window : windows)
		storage.registerWindow(window, windowDesc(2u, 1u));
	std::array<std::pair<TextureHandle, VkImageView>, 2> targets{};
	uint64_t frame_number = 0u;
	for (uint32_t generation = 0u; generation < 4u; ++generation) {
		// Resize like a viewport: publish replacement targets, then retire the old ones.
		const std::array replacements{create_texture(8u << generation),
									  create_texture(8u << generation)};
		for (const auto& target : targets) {
			if (target.first)
				storage.releaseAnonymousTexture(target.first);
		}
		storage.collect();
		targets = replacements;
		for (uint32_t unchanged_pass = 0u; unchanged_pass < 2u; ++unchanged_pass) {
			for (uint32_t frame_slot = 0u; frame_slot < targets.size(); ++frame_slot) {
				// Different window progress must not suppress either window's descriptor writes.
				for (const auto window : windows) {
					const FrameStorageDesc frame_desc{
						.frameSlot = frame_slot,
						.frameNumber = ++frame_number,
					};
					const auto frame = storage.beginFrame(window, frame_desc);
					const auto& target = targets[frame_slot];
					const std::array requested{target.first, target.first};
					const auto prepared = storage.prepareTextureBindings(frame, requested);
					const auto* binding = prepared.binding(target.first);
					FLOWUI_CHECK(binding != nullptr);
					FLOWUI_CHECK(binding->nativeImageView == target.second);
					if (unchanged_pass == 0u) {
						FLOWUI_CHECK(prepared.dirtyBindings.size() == (generation == 0u ? 2u : 1u));
						const auto replacement_write = std::find_if(
							prepared.dirtyBindings.begin(), prepared.dirtyBindings.end(),
							[&](const DescriptorWriteRecord& write) {
								return write.texture == target.first;
							});
						FLOWUI_CHECK(replacement_write != prepared.dirtyBindings.end());
						FLOWUI_CHECK(replacement_write->nativeImageView == target.second);
						FLOWUI_CHECK(replacement_write->descriptorIndex ==
									 binding->descriptorIndex);
					} else {
						FLOWUI_CHECK(prepared.dirtyBindings.empty());
					}
					storage.acknowledgeTextureBindings(frame, prepared.dirtyBindings);
					const auto submission = storage.noteSubmission(storage.sealFrame(frame));
					storage.noteCompleted(
						::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
				}
			}
		}
	}
	for (const auto& target : targets)
		storage.releaseAnonymousTexture(target.first);
	storage.releaseAnonymousTexture(fallback.first);
	storage.releaseSampler(sampler);
	for (const auto window : windows)
		storage.unregisterWindow(window, storage.completedSerial());
}

void testCachedDescriptorDependencyLifetimes(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	NativeTestResources resources(storage, vulkan.resourceOps());
	constexpr FlowUi::WindowId window = 73;
	constexpr uint32_t descriptorCapacity = 4;
	auto windowDescription = windowDesc(2, 1);
	windowDescription.initialTextureBindings = 1;
	windowDescription.maxTextureBindings = descriptorCapacity;
	storage.registerWindow(window, windowDescription);
	OwnedRendererLayout nativeLayout(vulkan.context(), descriptorCapacity);
	const auto layout = resources.publishLayout(
		RendererLayoutKey{.textureDescriptorCapacity = descriptorCapacity}, nativeLayout);
	FLOWUI_CHECK(layout.ownershipTransferred);
	nativeLayout.releaseToStorage();
	const WindowDescriptorBundleDesc bundleDescription{.window = window,
													   .layout = layout.handle,
													   .framesInFlight = 2,
													   .descriptorCapacity = descriptorCapacity};
	OwnedDescriptorPool nativePool(vulkan.context(), nativeLayout.globalsSetLayout(),
								   nativeLayout.texturesSetLayout(), 2, descriptorCapacity);
	const auto bundle = resources.adoptBindings(bundleDescription, nativePool);
	nativePool.releaseToStorage();
	struct TextureResources {
		TextureHandle texture{};
		ImageHandle image{};
		ImageViewHandle view{};
		SamplerHandle sampler{};
	};
	const auto createTexture = [&](const SamplerDesc& sampling) {
		TextureResources result;
		result.image =
			storage.createImage(ImageDesc{.width = 4, .height = 4, .usage = ImageUsage::Sampled});
		result.view = storage.createImageView(result.image, {});
		result.sampler = storage.acquireSampler(sampling);
		result.texture = storage.createAnonymousTexture(
			TextureViewDesc{.imageView = result.view, .sampler = result.sampler});
		storage.releaseImageView(result.view);
		storage.releaseImage(result.image);
		storage.releaseSampler(result.sampler);
		return result;
	};
	const auto fallback = createTexture({});
	storage.setFallbackTexture(fallback.texture);
	const auto previous =
		createTexture(SamplerDesc{.minFilter = FlowUi::detail::storage::FilterMode::Nearest,
								  .addressU = FlowUi::detail::storage::AddressMode::Repeat});
	bool exerciseRetirementContention = true;
	const auto applyBindings = [&](const auto& frame, TextureHandle texture, bool complete = true) {
		const std::array requested{texture};
		const auto prepared = storage.prepareTextureBindings(frame, requested);
		FlowUi::detail::storage::SubmissionReservation unrelatedReservation;
		FlowUi::detail::storage::SubmissionToken unrelatedReceipt;
		constexpr FlowUi::WindowId unrelatedWindow = 74;
		if (exerciseRetirementContention) {
			exerciseRetirementContention = false;
			storage.registerWindow(unrelatedWindow, windowDesc(1, 1));
			const auto unrelatedFrame = storage.beginFrame(unrelatedWindow, {.frameNumber = 1});
			std::array<BufferHandle, 192> unrelatedBuffers{};
			for (auto& buffer : unrelatedBuffers)
				buffer =
					storage.createBuffer(BufferDesc{.size = 64, .usage = BufferUsage::Storage});
			storage.trackUse(unrelatedFrame, unrelatedBuffers.front());
			for (const auto buffer : unrelatedBuffers)
				storage.releaseBuffer(buffer);
			unrelatedReservation = FlowUi::test::requireValue(
				storage.reserveSubmission(storage.sealFrame(unrelatedFrame)));
			unrelatedReceipt = unrelatedReservation.submission();
		}
		const auto native = resources.bindings(bundle);
		std::array<VkDescriptorImageInfo, descriptorCapacity> infos{};
		std::array<VkWriteDescriptorSet, descriptorCapacity> writes{};
		FLOWUI_CHECK(prepared.dirtyBindings.size() <= descriptorCapacity);
		for (std::size_t writeIndex = 0; writeIndex < prepared.dirtyBindings.size(); ++writeIndex) {
			const auto& applied = prepared.dirtyBindings[writeIndex];
			infos[writeIndex] = {.sampler = applied.nativeSampler,
								 .imageView = applied.nativeImageView,
								 .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
			writes[writeIndex] = {.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
								  .dstSet = native.textureSets[frame.frameSlot],
								  .dstBinding = 0,
								  .dstArrayElement = applied.descriptorIndex,
								  .descriptorCount = 1,
								  .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
								  .pImageInfo = &infos[writeIndex]};
		}
		const size_t appliedCount = complete ? prepared.dirtyBindings.size()
											 : std::min<size_t>(prepared.dirtyBindings.size(), 1);
		vkUpdateDescriptorSets(vulkan.context().device, static_cast<uint32_t>(appliedCount),
							   writes.data(), 0, nullptr);
		size_t acknowledgementAllocations = 0;
		FlowUi::Status unrelatedCommit;
		{
			bindingAllocationProbe::Scope rejectAllocation{true};
			const auto applied = prepared.dirtyBindings.first(appliedCount);
			const auto first = applied.first(std::min<size_t>(appliedCount, 1));
			storage.acknowledgeTextureBindings(frame, first);
			storage.acknowledgeTextureBindings(frame, first);
			storage.acknowledgeTextureBindings(frame, applied.subspan(first.size()));
			storage.acknowledgeTextureBindings(frame, applied);
			if (unrelatedReservation)
				unrelatedCommit =
					storage.commitSubmission(std::move(unrelatedReservation), unrelatedReceipt);
			acknowledgementAllocations = rejectAllocation.count();
		}
		FLOWUI_CHECK(acknowledgementAllocations == 0 && unrelatedCommit);
		if (unrelatedReceipt) {
			storage.noteCompleted(
				::FlowUi::detail::renderer::CompletionProofAuthority::observe(unrelatedReceipt));
			storage.unregisterWindow(unrelatedWindow, unrelatedReceipt.serial);
		}
	};
	std::array<FlowUi::detail::storage::SubmissionToken, 2> submitted{};
	for (uint32_t frameSlot = 0; frameSlot < 2; ++frameSlot) {
		const auto frame = storage.beginFrame(window, {.frameSlot = frameSlot, .frameNumber = 1});
		applyBindings(frame, previous.texture);
		submitted[frameSlot] = storage.noteSubmission(storage.sealFrame(frame));
	}
	storage.releaseAnonymousTexture(previous.texture);
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submitted[0]));
	storage.collect();
	FLOWUI_CHECK(!storage.textureRetirementComplete(previous.texture));
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submitted[1]));
	storage.collect();
	FLOWUI_CHECK(storage.textureRetirementComplete(previous.texture));
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::ImageView, previous.view.index,
										previous.view.generation));
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::Sampler, previous.sampler.index,
										previous.sampler.generation));
	// A partially applied batch retains only the entries actually written to native sets.
	storage.resetTextureBindings(window, 0);
	const auto abandoned = createTexture(
		SamplerDesc{.addressU = FlowUi::detail::storage::AddressMode::MirroredRepeat});
	const auto partialFrame = storage.beginFrame(window, {.frameSlot = 0, .frameNumber = 2});
	applyBindings(partialFrame, abandoned.texture, false);
	storage.releaseAnonymousTexture(abandoned.texture);
	storage.cancelFrame(partialFrame);
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::ImageView, abandoned.view.index,
										 abandoned.view.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuImage, abandoned.image.index,
										 abandoned.image.generation));
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::ImageView, previous.view.index,
										previous.view.generation));
	// Reclaiming the logical texture must not require retiring the native descriptor pool.
	const auto replacement =
		createTexture(SamplerDesc{.addressU = FlowUi::detail::storage::AddressMode::ClampToBorder});
	FLOWUI_CHECK(replacement.texture.index == previous.texture.index);
	FLOWUI_CHECK(replacement.texture.generation != previous.texture.generation);
	const auto firstReplacementFrame =
		storage.beginFrame(window, {.frameSlot = 0, .frameNumber = 2});
	applyBindings(firstReplacementFrame, replacement.texture);
	storage.cancelFrame(firstReplacementFrame);
	storage.collect();
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::ImageView, previous.view.index,
										previous.view.generation));
	// Resetting acknowledgement has not physically overwritten slot one's cached native entry.
	storage.resetTextureBindings(window, 1);
	storage.collect();
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::ImageView, previous.view.index,
										previous.view.generation));
	const auto secondReplacementFrame =
		storage.beginFrame(window, {.frameSlot = 1, .frameNumber = 2});
	applyBindings(secondReplacementFrame, replacement.texture);
	const auto replacementSubmission =
		storage.noteSubmission(storage.sealFrame(secondReplacementFrame));
	storage.collect();
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::ImageView, previous.view.index,
										 previous.view.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuImage, previous.image.index,
										 previous.image.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::Sampler, previous.sampler.index,
										 previous.sampler.generation));
	// A replaced native pool retains its own applied versions while accepted users remain.
	OwnedDescriptorPool nextNativePool(vulkan.context(), nativeLayout.globalsSetLayout(),
									   nativeLayout.texturesSetLayout(), 2, descriptorCapacity);
	const auto nextBundle = resources.adoptBindings(bundleDescription, nextNativePool);
	nextNativePool.releaseToStorage();
	storage.releaseAnonymousTexture(replacement.texture);
	storage.collect();
	FLOWUI_CHECK(storage.validateHandle(ResourceKind::ImageView, replacement.view.index,
										replacement.view.generation));
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(replacementSubmission));
	storage.collect();
	FLOWUI_CHECK(
		!storage.validateHandle(ResourceKind::RendererBinding, bundle.index, bundle.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::ImageView, replacement.view.index,
										 replacement.view.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::GpuImage, replacement.image.index,
										 replacement.image.generation));
	storage.releaseRendererBinding(nextBundle);
	storage.unregisterWindow(window, replacementSubmission.serial);
	storage.releaseNativeGroup(layout.handle);
	storage.releaseAnonymousTexture(fallback.texture);
	storage.collect();
}

void testWindowAndFrameLocality(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	storage.registerWindow(81u, windowDesc(2, 1));
	storage.registerWindow(82u, windowDesc(2, 1));

	BufferDesc windowBufferDesc = trackedBufferDesc(81u);
	windowBufferDesc.sharing = ResourceSharing::WindowLocal;
	const BufferHandle windowBuffer = storage.createBuffer(windowBufferDesc);
	BufferDesc frameBufferDesc = trackedBufferDesc(81u);
	frameBufferDesc.sharing = ResourceSharing::FrameLocal;
	frameBufferDesc.frameSlot = 0;
	const BufferHandle frameBuffer = storage.createBuffer(frameBufferDesc);

	ImageDesc windowImageDesc{};
	windowImageDesc.format = PixelFormat::Rgba8Unorm;
	windowImageDesc.usage = ImageUsage::Sampled;
	windowImageDesc.memory = MemoryPreference::DeviceLocal;
	windowImageDesc.sharing = ResourceSharing::WindowLocal;
	windowImageDesc.window = 81u;
	const ImageHandle windowImage = storage.createImage(windowImageDesc);
	ImageDesc frameImageDesc = windowImageDesc;
	frameImageDesc.sharing = ResourceSharing::FrameLocal;
	frameImageDesc.frameSlot = 0;
	const ImageHandle frameImage = storage.createImage(frameImageDesc);
	const auto windowImageView = storage.createImageView(windowImage, ImageViewDesc{});
	const auto frameImageView = storage.createImageView(frameImage, ImageViewDesc{});
	const SamplerHandle sampler = storage.acquireSampler(SamplerDesc{});
	const ResourceKey windowTextureKey{
		.domain = ResourceDomain::Image,
		.name = storage.intern("window-local texture"),
		.window = 81u,
	};
	const ResourceKey frameTextureKey{
		.domain = ResourceDomain::Image,
		.name = storage.intern("frame-slot-local texture"),
		.window = 81u,
	};
	const TextureHandle windowTexture = storage.publishTexture(
		windowTextureKey, TextureViewDesc{.imageView = windowImageView, .sampler = sampler}, nullptr);
	const TextureHandle frameTexture = storage.publishTexture(
		frameTextureKey, TextureViewDesc{.imageView = frameImageView, .sampler = sampler}, nullptr);

	const auto ownerSlot0 = storage.beginFrame(81u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const auto ownerSlot1 = storage.beginFrame(81u, FrameStorageDesc{.frameSlot = 1, .frameNumber = 1});
	const auto otherWindow = storage.beginFrame(82u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const std::array validOwnerUses{
		ResourceUse{ResourceKind::GpuBuffer, windowBuffer.packed()},
		ResourceUse{ResourceKind::GpuBuffer, frameBuffer.packed()},
		ResourceUse{ResourceKind::GpuImage, windowImage.packed()},
		ResourceUse{ResourceKind::GpuImage, frameImage.packed()},
		ResourceUse{ResourceKind::TextureView, windowTexture.packed()},
		ResourceUse{ResourceKind::TextureView, frameTexture.packed()},
	};
	storage.trackUses(ownerSlot0, validOwnerUses);
	storage.trackUse(ownerSlot1, windowBuffer);
	storage.trackUse(ownerSlot1, windowImage);
	const std::array validWindowTextureUse{
		ResourceUse{ResourceKind::TextureView, windowTexture.packed()},
	};
	storage.trackUses(ownerSlot1, validWindowTextureUse);

	auto expectRejected = [&](const auto& frame, ResourceKind kind, uint64_t packedHandle) {
		const std::array use{ResourceUse{kind, packedHandle}};
		FLOWUI_CHECK_THROWS(storage.trackUses(frame, use));
	};
	expectRejected(otherWindow, ResourceKind::GpuBuffer, windowBuffer.packed());
	expectRejected(otherWindow, ResourceKind::GpuImage, windowImage.packed());
	expectRejected(otherWindow, ResourceKind::TextureView, windowTexture.packed());
	expectRejected(ownerSlot1, ResourceKind::GpuBuffer, frameBuffer.packed());
	expectRejected(ownerSlot1, ResourceKind::GpuImage, frameImage.packed());
	expectRejected(ownerSlot1, ResourceKind::TextureView, frameTexture.packed());

	FLOWUI_CHECK_THROWS(storage.beginBufferWrite(
		otherWindow, windowBuffer, 0, 4, BufferWriteMode::Default));
	FLOWUI_CHECK_THROWS(storage.beginBufferWrite(
		ownerSlot1, frameBuffer, 0, 4, BufferWriteMode::Default));

	storage.cancelFrame(ownerSlot0);
	storage.cancelFrame(ownerSlot1);
	storage.cancelFrame(otherWindow);
	FLOWUI_CHECK(storage.removeTexture(windowTextureKey, 0));
	FLOWUI_CHECK(storage.removeTexture(frameTextureKey, 0));
	storage.releaseBuffer(windowBuffer, 0);
	storage.releaseBuffer(frameBuffer, 0);
	storage.releaseImageView(windowImageView, 0);
	storage.releaseImageView(frameImageView, 0);
	storage.releaseSampler(sampler, 0);
	storage.releaseImage(windowImage, 0);
	storage.releaseImage(frameImage, 0);
	storage.collect();
	storage.unregisterWindow(81u, 0);
	FLOWUI_CHECK_THROWS(storage.registerWindow(81u, windowDesc(1, 1)));
	storage.unregisterWindow(82u, 0);
}

void testRendererResourceOwnership(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	NativeTestResources resources(storage, vulkan.resourceOps());
	WindowStorageDesc rendererWindow = windowDesc(2, 1);
	rendererWindow.maxTextureBindings = 8;
	storage.registerWindow(71u, rendererWindow);
	storage.registerWindow(72u, windowDesc(1, 1));

	constexpr uint32_t descriptorCapacity = 8;
	const RendererLayoutKey layoutKey{
		.textureDescriptorCapacity = descriptorCapacity,
		.shaderInterfaceRevision = 3,
		.pushConstantBytes = 0,
		.descriptorFeatureFlags = 0,
	};
	OwnedRendererLayout firstNative(vulkan.context(), descriptorCapacity);
	const auto firstPublication = resources.publishLayout(layoutKey, firstNative, 0);
	FLOWUI_CHECK(firstPublication.handle);
	FLOWUI_CHECK(firstPublication.ownershipTransferred);
	firstNative.releaseToStorage();

	OwnedRendererLayout duplicateNative(vulkan.context(), descriptorCapacity);
	const auto duplicatePublication = resources.publishLayout(layoutKey, duplicateNative, 0);
	FLOWUI_CHECK(duplicatePublication.handle == firstPublication.handle);
	FLOWUI_CHECK(!duplicatePublication.ownershipTransferred);
	const RendererLayoutHandle acquired = resources.acquireLayout(layoutKey);
	FLOWUI_CHECK(acquired == firstPublication.handle);
	const NativeRendererLayout storedLayout = resources.layout(firstPublication.handle);
	FLOWUI_CHECK(storedLayout.globalsSetLayout == firstNative.native().globalsSetLayout);
	FLOWUI_CHECK(storedLayout.texturesSetLayout == firstNative.native().texturesSetLayout);
	FLOWUI_CHECK(storedLayout.pipelineLayout == firstNative.native().pipelineLayout);

	const RendererPipelineKey pipelineKey{
		.layout = firstPublication.handle,
		.nativeColorFormat = VK_FORMAT_R8G8B8A8_UNORM,
		.sampleCount = 1,
		.pipelineStateRevision = 5,
	};
	OwnedPipelineBundle firstPipelines(vulkan.context(), firstNative.pipelineLayout());
	FLOWUI_CHECK(firstPipelines.distinct());
	const auto firstPipelinePublication =
		resources.publishPipelines(pipelineKey, firstPipelines, 0);
	FLOWUI_CHECK(firstPipelinePublication.handle);
	FLOWUI_CHECK(firstPipelinePublication.ownershipTransferred);
	firstPipelines.releaseToStorage();

	OwnedPipelineBundle duplicatePipelines(vulkan.context(), firstNative.pipelineLayout());
	FLOWUI_CHECK(duplicatePipelines.distinct());
	const auto duplicatePipelinePublication =
		resources.publishPipelines(pipelineKey, duplicatePipelines, 0);
	FLOWUI_CHECK(duplicatePipelinePublication.handle == firstPipelinePublication.handle);
	FLOWUI_CHECK(!duplicatePipelinePublication.ownershipTransferred);
	const RendererPipelineBundleHandle acquiredPipelines = resources.acquirePipelines(pipelineKey);
	FLOWUI_CHECK(acquiredPipelines == firstPipelinePublication.handle);
	const NativeRendererPipelineBundle storedPipelines =
		resources.pipelines(firstPipelinePublication.handle);
	FLOWUI_CHECK(storedPipelines.pipelineLayout == firstPipelines.native().pipelineLayout);
	FLOWUI_CHECK(storedPipelines.pipelines == firstPipelines.native().pipelines);

	OwnedDescriptorPool descriptorPool(
		vulkan.context(), firstNative.globalsSetLayout(), firstNative.texturesSetLayout(), 2, descriptorCapacity);
	const VkDescriptorSet originalGlobalsSet = descriptorPool.globalsSets().front();
	const VkDescriptorSet originalTextureSet = descriptorPool.textureSets().front();
	const WindowDescriptorBundleDesc bundleDesc{
		.window = 71u,
		.layout = firstPublication.handle,
		.framesInFlight = 2,
		.descriptorCapacity = descriptorCapacity,
	};
	const WindowDescriptorBundleHandle bundle = resources.adoptBindings(bundleDesc, descriptorPool);
	FLOWUI_CHECK(bundle);
	const VkDescriptorPool descriptorPoolBits = descriptorPool.poolBits();
	descriptorPool.releaseToStorage();
	descriptorPool.globalsSets().front() = 0;
	descriptorPool.textureSets().front() = 0;
	const auto storedBundle = resources.bindings(bundle);
	FLOWUI_CHECK(storedBundle.descriptorPool == descriptorPoolBits);
	FLOWUI_CHECK(storedBundle.globalsSets.size() == 2);
	FLOWUI_CHECK(storedBundle.textureSets.size() == 2);
	FLOWUI_CHECK(storedBundle.globalsSets.front() == originalGlobalsSet);
	FLOWUI_CHECK(storedBundle.textureSets.front() == originalTextureSet);
	FLOWUI_CHECK(storedBundle.descriptorCapacity == descriptorCapacity);

	OwnedDescriptorPool rejectedPool(
		vulkan.context(), firstNative.globalsSetLayout(), firstNative.texturesSetLayout(), 2, descriptorCapacity);
	WindowDescriptorBundleDesc rejectedDesc = bundleDesc;
	rejectedDesc.descriptorCapacity = descriptorCapacity - 1u;
	FLOWUI_CHECK_THROWS(resources.adoptBindings(rejectedDesc, rejectedPool));

	const auto wrongWindowFrame = storage.beginFrame(
		72u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const std::array wrongWindowUse{
		ResourceUse{ResourceKind::RendererBinding, bundle.packed()},
	};
	FLOWUI_CHECK_THROWS(storage.trackUses(wrongWindowFrame, wrongWindowUse));
	storage.cancelFrame(wrongWindowFrame);

	const auto frame = storage.beginFrame(71u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const std::array duplicateUses{
		FlowUi::detail::storage::useOf(firstPublication.handle),
		FlowUi::detail::storage::useOf(firstPublication.handle),
		FlowUi::detail::storage::useOf(firstPipelinePublication.handle),
		FlowUi::detail::storage::useOf(firstPipelinePublication.handle),
		ResourceUse{ResourceKind::RendererBinding, bundle.packed()},
		ResourceUse{ResourceKind::RendererBinding, bundle.packed()},
	};
	storage.trackUses(frame, duplicateUses);
	storage.releaseRendererBinding(bundle, 0);
	storage.releaseNativeGroup(firstPipelinePublication.handle, 0);
	storage.releaseNativeGroup(duplicatePipelinePublication.handle, 0);
	storage.releaseNativeGroup(acquiredPipelines, 0);
	storage.releaseNativeGroup(firstPublication.handle, 0);
	storage.releaseNativeGroup(duplicatePublication.handle, 0);
	storage.releaseNativeGroup(acquired, 0);
	FLOWUI_CHECK(resources.bindings(bundle).descriptorPool != 0);
	FLOWUI_CHECK(resources.pipelines(firstPipelinePublication.handle).pipelines[0] != 0);
	FLOWUI_CHECK(resources.layout(firstPublication.handle).pipelineLayout != 0);

	const auto submission = storage.noteSubmission(storage.sealFrame(frame));
	FLOWUI_CHECK(resources.bindings(bundle).descriptorPool == 0);
	FLOWUI_CHECK(resources.pipelines(firstPipelinePublication.handle).pipelines[0] == 0);
	FLOWUI_CHECK(resources.layout(firstPublication.handle).pipelineLayout != 0);
	storage.collect();
	FLOWUI_CHECK(resources.layout(firstPublication.handle).pipelineLayout != 0);
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
	FLOWUI_CHECK_THROWS(storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission)));
	storage.collect();
	FLOWUI_CHECK(resources.bindings(bundle).descriptorPool == 0);
	FLOWUI_CHECK(resources.pipelines(firstPipelinePublication.handle).pipelines[0] == 0);
	FLOWUI_CHECK(resources.layout(firstPublication.handle).pipelineLayout == 0);
	FLOWUI_CHECK(
		!storage.validateHandle(ResourceKind::RendererBinding, bundle.index, bundle.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::RendererObject,
										 firstPublication.handle.registration.index,
										 firstPublication.handle.registration.generation));
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::RendererObject,
										 firstPipelinePublication.handle.registration.index,
										 firstPipelinePublication.handle.registration.generation));

	storage.unregisterWindow(71u, submission.serial);
	storage.unregisterWindow(72u, 0);
}

void testDescriptorBundleReplacement(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	NativeTestResources resources(storage, vulkan.resourceOps());

	ImageDesc imageDesc{};
	imageDesc.format = PixelFormat::Rgba8Unorm;
	imageDesc.usage = ImageUsage::Sampled;
	imageDesc.memory = MemoryPreference::DeviceLocal;
	const ImageHandle image = storage.createImage(imageDesc);
	const auto imageView = storage.createImageView(image, ImageViewDesc{});
	const SamplerHandle sampler = storage.acquireSampler(SamplerDesc{});
	const TextureViewDesc textureDesc{.imageView = imageView, .sampler = sampler};
	const TextureHandle fallback = storage.publishTexture(ResourceKey{
		.domain = ResourceDomain::Image,
		.name = storage.intern("descriptor replacement fallback"),
		.window = 0,
	}, textureDesc, nullptr);
	const TextureHandle texture = storage.publishTexture(ResourceKey{
		.domain = ResourceDomain::Image,
		.name = storage.intern("descriptor replacement texture"),
		.window = 0,
	}, textureDesc, nullptr);
	storage.setFallbackTexture(fallback);
	storage.releaseImageView(imageView, 0);
	storage.releaseSampler(sampler, 0);
	storage.releaseImage(image, 0);

	constexpr uint32_t descriptorCapacity = 4;
	WindowStorageDesc window = windowDesc(1, 1);
	window.initialTextureBindings = descriptorCapacity;
	window.maxTextureBindings = descriptorCapacity;
	storage.registerWindow(91u, window);
	const RendererLayoutKey layoutKey{
		.textureDescriptorCapacity = descriptorCapacity,
		.shaderInterfaceRevision = 9,
		.pushConstantBytes = 0,
		.descriptorFeatureFlags = 0,
	};
	OwnedRendererLayout nativeLayout(vulkan.context(), descriptorCapacity);
	const auto layoutPublication = resources.publishLayout(layoutKey, nativeLayout, 0);
	FLOWUI_CHECK(layoutPublication.ownershipTransferred);
	nativeLayout.releaseToStorage();
	const WindowDescriptorBundleDesc descriptorDesc{
		.window = 91u,
		.layout = layoutPublication.handle,
		.framesInFlight = 1,
		.descriptorCapacity = descriptorCapacity,
	};

	OwnedDescriptorPool firstPool(
		vulkan.context(), nativeLayout.globalsSetLayout(), nativeLayout.texturesSetLayout(), 1, descriptorCapacity);
	const WindowDescriptorBundleHandle firstBundle =
		resources.adoptBindings(descriptorDesc, firstPool);
	firstPool.releaseToStorage();

	const auto firstFrame = storage.beginFrame(91u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const std::array textures{texture};
	const auto firstWrites = storage.prepareTextureBindings(firstFrame, textures);
	FLOWUI_CHECK(firstWrites.dirtyBindings.size() == 2);
	std::vector<DescriptorWriteRecord> firstApplied(
		firstWrites.dirtyBindings.begin(), firstWrites.dirtyBindings.end());
	storage.acknowledgeTextureBindings(firstFrame, firstApplied);
	FLOWUI_CHECK(storage.prepareTextureBindings(firstFrame, textures).dirtyBindings.empty());
	const std::array firstUse{
		ResourceUse{ResourceKind::RendererBinding, firstBundle.packed()},
	};
	storage.trackUses(firstFrame, firstUse);
	const auto firstSubmission = storage.noteSubmission(storage.sealFrame(firstFrame));

	OwnedDescriptorPool replacementPool(
		vulkan.context(), nativeLayout.globalsSetLayout(), nativeLayout.texturesSetLayout(), 1, descriptorCapacity);
	const WindowDescriptorBundleHandle replacementBundle =
		resources.adoptBindings(descriptorDesc, replacementPool);
	replacementPool.releaseToStorage();
	FLOWUI_CHECK(replacementBundle != firstBundle);
	FLOWUI_CHECK(resources.bindings(firstBundle).descriptorPool == 0);
	FLOWUI_CHECK(resources.bindings(replacementBundle).descriptorPool != 0);
	FLOWUI_CHECK(!storage.validateHandle(ResourceKind::RendererBinding, firstBundle.index,
										 firstBundle.generation));
	storage.collect();
	FLOWUI_CHECK(resources.bindings(replacementBundle).descriptorPool != 0);

	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(firstSubmission));
	storage.collect();
	const auto replacementFrame = storage.beginFrame(
		91u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 2});
	const auto replacementWrites = storage.prepareTextureBindings(replacementFrame, textures);
	FLOWUI_CHECK(replacementWrites.dirtyBindings.size() == 2);
	std::vector<DescriptorWriteRecord> replacementApplied(
		replacementWrites.dirtyBindings.begin(), replacementWrites.dirtyBindings.end());
	storage.acknowledgeTextureBindings(replacementFrame, replacementApplied);
	const std::array replacementUse{
		ResourceUse{ResourceKind::RendererBinding, replacementBundle.packed()},
	};
	storage.trackUses(replacementFrame, replacementUse);
	storage.releaseRendererBinding(replacementBundle, 0);
	storage.releaseNativeGroup(layoutPublication.handle, 0);
	const auto replacementSubmission =
		storage.noteSubmission(storage.sealFrame(replacementFrame));
	FLOWUI_CHECK(resources.bindings(replacementBundle).descriptorPool == 0);
	FLOWUI_CHECK(resources.layout(layoutPublication.handle).pipelineLayout != 0);
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(replacementSubmission));
	storage.collect();
	FLOWUI_CHECK(resources.layout(layoutPublication.handle).pipelineLayout == 0);
	storage.unregisterWindow(91u, replacementSubmission.serial);
}

void testAcceptedUploadCommitDoesNotAllocate(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	storage.initialize(testConfig());
	std::array<std::byte, 64> bytes{};
	const auto source = storage.createBlob(bytes, 0);
	const auto destination = storage.createBuffer(
		{.size = bytes.size(), .usage = BufferUsage::Storage | BufferUsage::TransferDestination});
	const auto ticket =
		storage.enqueueUpload({.byteCount = bytes.size(),
							   .source = source,
							   .destinationBuffer = destination,
							   .destination = FlowUi::detail::storage::UploadDestination::Buffer,
							   .releaseSourceWhenComplete = true});
	auto result = FlowUi::test::requireValue(storage.prepareUpload());
	FLOWUI_CHECK(result.has_value());
	auto prepared = std::move(*result);
	const auto receipt = prepared.submission();
	FLOWUI_CHECK(receipt.scope == FlowUi::detail::storage::FrameScope::TransferJob);
	struct FenceOwner {
		VkDevice device;
		VkFence fence = VK_NULL_HANDLE;
		~FenceOwner() {
			if (fence)
				vkDestroyFence(device, fence, nullptr);
		}
	} fence{vulkan.context().device};
	VkFenceCreateInfo fenceInfo{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
	FLOWUI_CHECK(vkCreateFence(fence.device, &fenceInfo, nullptr, &fence.fence) == VK_SUCCESS);
	const VkCommandBuffer commands = prepared.payload()->commandBuffer();
	VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
	submit.commandBufferCount = 1;
	submit.pCommandBuffers = &commands;
	FLOWUI_CHECK(vkQueueSubmit(vulkan.context().graphicsQ, 1, &submit, fence.fence) == VK_SUCCESS);
	FlowUi::Status committed;
	size_t allocations = 0;
	{
		bindingAllocationProbe::Scope rejectAllocation{true};
		committed = storage.commitUpload(std::move(prepared), receipt);
		allocations = rejectAllocation.count();
	}
	FLOWUI_CHECK(committed && allocations == 0 && !prepared);
	FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Uploading);
	FLOWUI_CHECK(vkWaitForFences(fence.device, 1, &fence.fence, VK_TRUE, UINT64_MAX) == VK_SUCCESS);
	storage.noteCompleted(::FlowUi::detail::renderer::CompletionProofAuthority::observe(receipt));
	FLOWUI_CHECK(storage.uploadState(ticket) == ResourceState::Ready);
	storage.releaseBuffer(destination);
	storage.collect();
}

void testManagerRecordsAndFailureRollback(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	storage.registerWindow(301u, windowDesc(1, 1));
	int destroyed = 0;
	ManagerRecordTestArgs sharedArgs{17, &destroyed};
	const ResourceKey sharedKey{
		.domain = ResourceDomain::Internal,
		.name = storage.intern("phase5 shared manager record"),
	};
	const uint64_t initialRevision = storage.managerSharedRevision();
	for (uint32_t checkpoint = 1; checkpoint <= 4; ++checkpoint) {
		storage.setManagerFailureCountdown(checkpoint);
		FLOWUI_CHECK_THROWS(storage.createManagerRecord(managerRecordDesc(sharedKey, sharedArgs)));
		FLOWUI_CHECK(!storage.findManagerRecord(sharedKey, ResourceKind::ManagerRoot));
		FLOWUI_CHECK(storage.managerSharedRevision() == initialRevision);
	}
	FLOWUI_CHECK(destroyed == 1); // the final injected failure occurs after construction

	storage.setManagerFailureCountdown(0);
	const ManagerRecordHandle shared = storage.createManagerRecord(managerRecordDesc(sharedKey, sharedArgs));
	FLOWUI_CHECK(shared);
	auto* sharedState = static_cast<ManagerRecordTestState*>(
		storage.managerRecordData(shared, ResourceKind::ManagerRoot));
	FLOWUI_CHECK(sharedState != nullptr && sharedState->value == 17);
	FLOWUI_CHECK(storage.managerSharedRevision() > initialRevision);

	const auto frame = storage.beginFrame(301u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const auto managerView = storage.managerFrameView(frame);
	FLOWUI_CHECK(managerView.sharedRevision == frame.managerSharedRevision);
	storage.cancelFrame(frame);
	storage.noteManagerMutation(301u);
	FLOWUI_CHECK(storage.managerWindowRevision(301u) > managerView.windowRevision);

	ManagerRecordTestArgs localArgs{29, &destroyed};
	const ResourceKey localKey{
		.domain = ResourceDomain::Viewport,
		.name = storage.intern("phase5 local manager record"),
		.window = 301u,
	};
	const ManagerRecordHandle local = storage.createManagerRecord(managerRecordDesc(localKey, localArgs));
	FLOWUI_CHECK(local);
	storage.releaseWindowManagerRecords(301u);
	FLOWUI_CHECK(!storage.managerRecordData(local, ResourceKind::ManagerRoot));
	FLOWUI_CHECK(destroyed == 2);
	FLOWUI_CHECK(storage.removeManagerRecord(sharedKey, ResourceKind::ManagerRoot));
	FLOWUI_CHECK(destroyed == 3);
	storage.unregisterWindow(301u, 0);
}

void testPersistentAlignedRecordsAndFailureRollback(
	FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	storage.registerWindow(401u, windowDesc(1, 1));
	PersistentRecordTestHeader::resetCounts();
	PersistentRecordTestPayload::resetCounts();
	int payloadDestructions = 0;

	const auto createStateRecord = [&](int value) {
		return createTypedPersistentRecord<
			PersistentRecordTestHeader,
			PersistentRecordTestPayload>(
			storage,
			PersistentRecordCreateInfo{
				.kind = ResourceKind::UiElementState,
				.window = 401u,
				.debugName = storage.intern("phase-b element state"),
			},
			[](PersistentRecordTestHeader& header, const auto& layout) noexcept {
				header.marker = 0xfeedbeefull;
				header.payloadOffset = layout.payloadOffset;
			},
			value,
			&payloadDestructions);
	};

	for (uint32_t checkpoint = 1; checkpoint <= 4; ++checkpoint) {
		storage.setRecordFailureCountdown(checkpoint);
		FLOWUI_CHECK_THROWS(createStateRecord(17));
		FLOWUI_CHECK(storage.resourceStats(ResourceKind::UiElementState).live == 0);
	}
	// Only checkpoint four reaches a fully constructed record before failing to
	// publish it; both objects must be rolled back exactly once.
	FLOWUI_CHECK(PersistentRecordTestHeader::constructions == 1);
	FLOWUI_CHECK(PersistentRecordTestHeader::destructions == 1);
	FLOWUI_CHECK(PersistentRecordTestPayload::constructions == 1);
	FLOWUI_CHECK(PersistentRecordTestPayload::destructions == 1);
	FLOWUI_CHECK(payloadDestructions == 1);

	storage.setRecordFailureCountdown(0);
	const PersistentRecordHandle first = createStateRecord(31);
	FLOWUI_CHECK(first);
	FLOWUI_CHECK(storage.validateHandle(
		ResourceKind::UiElementState, first.index, first.generation));
	auto firstView = typedPersistentRecord<
		PersistentRecordTestHeader,
		PersistentRecordTestPayload>(storage, first, ResourceKind::UiElementState);
	FLOWUI_CHECK(firstView);
	FLOWUI_CHECK(firstView.header->marker == 0xfeedbeefull);
	FLOWUI_CHECK(firstView.payload->value == 31);
	FLOWUI_CHECK(reinterpret_cast<uintptr_t>(firstView.payload) %
		alignof(PersistentRecordTestPayload) == 0);
	FLOWUI_CHECK(firstView.header->payloadOffset >= sizeof(PersistentRecordTestHeader));
	FLOWUI_CHECK(!storage.persistentRecord(first, ResourceKind::UiElementResources));

#if FLOW_UI_DEV_MODE
	const auto stateStats = storage.resourceStats(ResourceKind::UiElementState);
	FLOWUI_CHECK(stateStats.live == 1);
	FLOWUI_CHECK(stateStats.ready == 1);
	FLOWUI_CHECK(stateStats.liveBytes >=
		sizeof(PersistentRecordTestHeader) + sizeof(PersistentRecordTestPayload));
#endif

	FLOWUI_CHECK(storage.removePersistentRecord(first, ResourceKind::UiElementState));
	FLOWUI_CHECK(!storage.validateHandle(
		ResourceKind::UiElementState, first.index, first.generation));
	FLOWUI_CHECK(!storage.persistentRecord(first, ResourceKind::UiElementState));
	FLOWUI_CHECK(!storage.removePersistentRecord(first, ResourceKind::UiElementState));

	const PersistentRecordHandle replacement = createStateRecord(47);
	FLOWUI_CHECK(replacement.index == first.index);
	FLOWUI_CHECK(replacement.generation != first.generation);
	FLOWUI_CHECK(!storage.persistentRecord(first, ResourceKind::UiElementState));
	FLOWUI_CHECK(typedPersistentRecord<
		PersistentRecordTestHeader,
		PersistentRecordTestPayload>(
		storage, replacement, ResourceKind::UiElementState).payload->value == 47);

	const int headerConstructionsBeforeThrow = PersistentRecordTestHeader::constructions;
	const int headerDestructionsBeforeThrow = PersistentRecordTestHeader::destructions;
	FLOWUI_CHECK_THROWS((createTypedPersistentRecord<
		PersistentRecordTestHeader,
		ThrowingPersistentPayload>(
		storage,
		PersistentRecordCreateInfo{
			.kind = ResourceKind::UiElementState,
			.window = 401u,
		},
		[](PersistentRecordTestHeader&, const auto&) noexcept {})));
	FLOWUI_CHECK(PersistentRecordTestHeader::constructions == headerConstructionsBeforeThrow + 1);
	FLOWUI_CHECK(PersistentRecordTestHeader::destructions == headerDestructionsBeforeThrow + 1);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(storage.resourceStats(ResourceKind::UiElementState).live == 1);
#endif

	FLOWUI_CHECK_THROWS((createTypedPersistentRecord<
		PersistentRecordTestHeader,
		PersistentRecordTestPayload>(
		storage,
		PersistentRecordCreateInfo{.kind = ResourceKind::UiElementState},
		[](PersistentRecordTestHeader&, const auto&) noexcept {},
		1,
		&payloadDestructions)));
	FLOWUI_CHECK_THROWS((createTypedPersistentRecord<
		PersistentRecordTestHeader,
		PersistentRecordTestPayload>(
		storage,
		PersistentRecordCreateInfo{
			.kind = ResourceKind::UiElementResources,
			.window = 401u,
		},
		[](PersistentRecordTestHeader&, const auto&) noexcept {},
		1,
		&payloadDestructions)));

	const PersistentRecordHandle resources = createTypedPersistentRecord<
		PersistentRecordTestHeader,
		PersistentRecordTestPayload>(
		storage,
		PersistentRecordCreateInfo{
			.kind = ResourceKind::UiElementResources,
			.window = FlowUi::InvalidWindowId,
			.debugName = storage.intern("phase-b element resources"),
		},
		[](PersistentRecordTestHeader& header, const auto& layout) noexcept {
			header.payloadOffset = layout.payloadOffset;
		},
		73,
		&payloadDestructions);
	const auto resourceView = storage.persistentRecord(
		resources, ResourceKind::UiElementResources);
	FLOWUI_CHECK(resourceView);
	FLOWUI_CHECK(resourceView.window == FlowUi::InvalidWindowId);
	FLOWUI_CHECK(resourceView.kind == ResourceKind::UiElementResources);

	storage.releaseWindowPersistentRecords(401u);
	FLOWUI_CHECK(!storage.persistentRecord(replacement, ResourceKind::UiElementState));
	FLOWUI_CHECK(storage.persistentRecord(resources, ResourceKind::UiElementResources));
	FLOWUI_CHECK(storage.removePersistentRecord(resources, ResourceKind::UiElementResources));
	storage.unregisterWindow(401u, 0);
}

void testAnonymousTextureExactRetirement(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	ImageDesc imageDesc{};
	imageDesc.usage = ImageUsage::Sampled;
	imageDesc.format = PixelFormat::Rgba8Unorm;
	const ImageHandle image = storage.createImage(imageDesc);
	const ImageViewHandle view = storage.createImageView(image, ImageViewDesc{});
	const SamplerHandle sampler = storage.acquireSampler(SamplerDesc{});
	const ResourceKey fallbackKey{
		.domain = ResourceDomain::Internal,
		.name = storage.intern("phase5 fallback"),
	};
	const TextureHandle fallback = storage.publishTexture(
		fallbackKey, TextureViewDesc{.imageView = view, .sampler = sampler});
	storage.setFallbackTexture(fallback);
	const TextureHandle anonymous = storage.createAnonymousTexture(TextureViewDesc{
		.imageView = view, .sampler = sampler, .sourceWidth = 11, .sourceHeight = 7,
	});
	FLOWUI_CHECK(storage.textureMetadata(anonymous).sourceWidth == 11);

	storage.registerWindow(302u, windowDesc(1, 1));
	const auto frame = storage.beginFrame(302u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	const std::array requested{anonymous};
	const auto prepared = storage.prepareTextureBindings(frame, requested);
	storage.acknowledgeTextureBindings(frame, prepared.dirtyBindings);
	const auto submission = storage.noteSubmission(storage.sealFrame(frame));
	storage.releaseAnonymousTexture(anonymous);
	storage.collect();
	FLOWUI_CHECK(!storage.textureRetirementComplete(anonymous));
	storage.noteCompleted(
		::FlowUi::detail::renderer::CompletionProofAuthority::observe(submission));
	storage.collect();
	FLOWUI_CHECK(storage.textureRetirementComplete(anonymous));
	storage.unregisterWindow(302u, submission.serial);
	storage.releaseImageView(view);
	storage.releaseSampler(sampler);
	storage.releaseImage(image);
}

void testTelemetryConfiguration(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	FlowStorageSystem storage(vulkan.resourceOps());
	FlowUi::test::ScopedStorageCleanup storageCleanup(storage, vulkan);
	vulkan.configureStorage(storage);
	storage.initialize(testConfig());
	storage.registerWindow(41u, windowDesc(1, 1));
	const auto block = storage.allocatePersistent(32, alignof(std::max_align_t), MemoryClass::Persistent, 0);

#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(hasCapability(storage, StorageCapability::DevelopmentTelemetry));
	const auto stats = storage.stats();
	FLOWUI_CHECK(stats.cpuSoftBudgetBytes == testConfig().cpuSoftBudgetBytes);
	FLOWUI_CHECK(stats.gpuSoftBudgetBytes == testConfig().gpuSoftBudgetBytes);
	FLOWUI_CHECK(stats.windowCount == 1);
	FLOWUI_CHECK(stats.cpu[static_cast<size_t>(MemoryClass::Persistent)].liveBytes >= 32);
	const auto snapshot = storage.windowSnapshot(41u);
	FLOWUI_CHECK(snapshot.window == 41u);
	FLOWUI_CHECK(snapshot.framesInFlight == 1);
	const auto frame = storage.beginFrame(41u, FrameStorageDesc{.frameSlot = 0, .frameNumber = 1});
	FLOWUI_CHECK(storage.frameArena(frame, MemoryClass::FrameTransient).allocate(24u) != nullptr);
	FLOWUI_CHECK(storage.frameArena(frame, MemoryClass::DecodeTransient).allocate(16u) != nullptr);
	FLOWUI_CHECK(storage.frameArena(frame, MemoryClass::UploadStaging).allocate(12u) != nullptr);
	FLOWUI_CHECK(storage.workerArena(frame, 0u).allocate(8u) != nullptr);
	FlowUi::detail::storage::StorageMemorySnapshot memorySnapshot{};
	storage.appendMemorySnapshot(
		FlowUi::detail::storage::StorageMemorySnapshotRequest{
			.detail = FlowUi::detail::storage::StorageMemoryDetail::IndividualResources,
		},
		memorySnapshot);
	FLOWUI_CHECK(memorySnapshot.mutationSequence != 0u);
	FLOWUI_CHECK(
		memorySnapshot.flags.has_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_resource_kinds));
	FLOWUI_CHECK(
		memorySnapshot.flags.has_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_windows));
	FLOWUI_CHECK(
		memorySnapshot.flags.has_flag(FlowUi::detail::storage::StorageMemorySnapshot::Flag::includes_individual_resources));
	FLOWUI_CHECK(memorySnapshot.resourceMetadataBytes >= memorySnapshot.resourceMetadataLiveBytes);
	FLOWUI_CHECK(!memorySnapshot.allocators.empty());
	FLOWUI_CHECK(std::any_of(
		memorySnapshot.allocators.begin(), memorySnapshot.allocators.end(), [](const auto& allocator) {
			return allocator.memoryClass == MemoryClass::UploadStaging &&
				allocator.liveBytes >= 12u && allocator.reservedBytes >= allocator.liveBytes;
		}));
	FLOWUI_CHECK(memorySnapshot.totals.cpu[
		static_cast<size_t>(MemoryClass::FrameTransient)].liveBytes >= 24u);
	FLOWUI_CHECK(memorySnapshot.totals.cpu[
		static_cast<size_t>(MemoryClass::DecodeTransient)].liveBytes >= 16u);
	FLOWUI_CHECK(memorySnapshot.totals.cpu[
		static_cast<size_t>(MemoryClass::UploadStaging)].liveBytes >= 12u);
	storage.cancelFrame(frame);
#else
	FLOWUI_CHECK(!hasCapability(storage, StorageCapability::DevelopmentTelemetry));
	const auto stats = storage.stats();
	FLOWUI_CHECK(stats.gpuLiveBytes == 0);
	FLOWUI_CHECK(stats.gpuRetiredBytes == 0);
	FLOWUI_CHECK(stats.cpuSoftBudgetBytes == 0);
	FLOWUI_CHECK(stats.gpuSoftBudgetBytes == 0);
	FLOWUI_CHECK(stats.windowCount == 0);
	for (const auto& memory : stats.cpu) {
		FLOWUI_CHECK(memory.reservedBytes == 0);
		FLOWUI_CHECK(memory.liveBytes == 0);
		FLOWUI_CHECK(memory.allocationCount == 0);
	}
	const auto resources = storage.resourceStats(ResourceKind::GpuBuffer);
	FLOWUI_CHECK(resources.kind == ResourceKind::GpuBuffer);
	FLOWUI_CHECK(resources.live == 0);
	FLOWUI_CHECK(resources.slots == 0);
#endif

	storage.releasePersistent(block);
	storage.unregisterWindow(41u, 0);
}

} // namespace

int main() {
	try {
		FlowUi::test::HeadlessVulkanFixture vulkan;
		std::cout << "Using headless Vulkan device: " << vulkan.deviceName() << '\n';
		std::cout << "Host-visible non-coherent memory: "
			<< (vulkan.hasNonCoherentHostVisibleMemory() ? "available" : "not available") << '\n';

		FlowUi::test::Runner runner;
		runner.run("typed Vulkan resource operations and move-only ownership",
				   [&] { testVulkanResourceOperations(vulkan); });
		runner.run("initialization and capabilities", [&] { testInitialization(vulkan); });
		runner.run("persistent pools, strings, and blobs", [&] { testPersistentStringsAndBlobs(vulkan); });
		runner.run("frame arenas, leases, and completion gating", [&] { testFrameArenasAndCompletion(vulkan); });
		runner.run("accepted async upload commit performs zero allocations",
				   [&] { testAcceptedUploadCommitDoesNotAllocate(vulkan); });
		runner.run("independent multi-window progress", [&] { testMultiWindowProgress(vulkan); });
		runner.run("direct and host-scratch buffer writes", [&] { testMappedWriteModes(vulkan); });
		runner.run("cold native image-view and sampler queries", [&] {
			testNativeImageViewAndSamplerQueries(vulkan);
		});
		runner.run("shared UI byte resource upload and retirement", [&] {
			testSharedUiByteResourceLifecycle(vulkan);
		});
		runner.run("frame-held resource lifetime and deduplication", [&] {
			testFrameHeldResourceLifetimes(vulkan);
		});
		runner.run("concurrent non-overlapping mapped writes", [&] {
			testConcurrentNonOverlappingWrites(vulkan);
		});
		runner.run("fallback and descriptor binding protocol", [&] { testTextureBindingProtocol(vulkan); });
		runner.run("viewport descriptor replacement across reused frame slots",
				   [&] { test_viewport_binding_replacement_across_frames(vulkan); });
		runner.run("native descriptor cache pins exact applied children until replacement or pool "
				   "retirement",
				   [&] { testCachedDescriptorDependencyLifetimes(vulkan); });
		runner.run("window and frame-slot resource locality",
				   [&] { testWindowAndFrameLocality(vulkan); });
		runner.run("typed renderer resource ownership",
				   [&] { testRendererResourceOwnership(vulkan); });
		runner.run("descriptor bundle replacement", [&] { testDescriptorBundleReplacement(vulkan); });
		runner.run("manager records, revisions, destruction, and failure rollback", [&] {
			testManagerRecordsAndFailureRollback(vulkan);
		});
		runner.run("persistent aligned records, generations, and failure rollback", [&] {
			testPersistentAlignedRecordsAndFailureRollback(vulkan);
		});
		runner.run("anonymous logical texture exact retirement", [&] {
			testAnonymousTextureExactRetirement(vulkan);
		});
		runner.run("development and production telemetry contract", [&] { testTelemetryConfiguration(vulkan); });
		return runner.finish();
	} catch (const FlowUi::test::VulkanUnavailable& error) {
#ifdef FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
#else
		std::cout << "SKIP: " << error.what() << '\n';
		return 77;
#endif
	}
}
