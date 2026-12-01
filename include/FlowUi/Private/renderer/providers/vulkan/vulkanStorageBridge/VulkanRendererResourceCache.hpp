#pragma once

#include "FlowUi/Private/renderer/RendererNativeGroupTypes.hpp"
#include "FlowUi/Private/renderer/RendererResourceAllocationConcept.hpp"
#include "FlowUi/Private/storageSystem/capacity/MemoryCapacityTargets.hpp"
#include "FlowUi/Public/errorManagement/Exception.hpp"
#include <algorithm>
#include <array>
#include <utility>
#include <vector>
#include <vulkan/vulkan.h>

namespace FlowUi::detail::renderer {

/** Sole native owner of one independently shareable Vulkan shader interface. */
struct VulkanLayoutGroup final {
	VkDevice device = VK_NULL_HANDLE;
	VkDescriptorSetLayout globalsSetLayout = VK_NULL_HANDLE;
	VkDescriptorSetLayout texturesSetLayout = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
	uint64_t domainIdentity = 0, deviceEpoch = 0;
	VulkanLayoutGroup() noexcept = default;
	VulkanLayoutGroup(VkDevice deviceValue, uint64_t domain, uint64_t epoch,
					  VkDescriptorSetLayout globals, VkDescriptorSetLayout textures,
					  VkPipelineLayout pipeline) noexcept
		: device(deviceValue), globalsSetLayout(globals), texturesSetLayout(textures),
		  pipelineLayout(pipeline), domainIdentity(domain), deviceEpoch(epoch) {}
	~VulkanLayoutGroup() noexcept { reset(); }
	VulkanLayoutGroup(VulkanLayoutGroup&& other) noexcept { *this = std::move(other); }
	VulkanLayoutGroup& operator=(VulkanLayoutGroup&& other) noexcept {
		if (this != &other) {
			reset();
			device = std::exchange(other.device, VK_NULL_HANDLE);
			globalsSetLayout = std::exchange(other.globalsSetLayout, VK_NULL_HANDLE);
			texturesSetLayout = std::exchange(other.texturesSetLayout, VK_NULL_HANDLE);
			pipelineLayout = std::exchange(other.pipelineLayout, VK_NULL_HANDLE);
			domainIdentity = std::exchange(other.domainIdentity, 0);
			deviceEpoch = std::exchange(other.deviceEpoch, 0);
		}
		return *this;
	}
	VulkanLayoutGroup(const VulkanLayoutGroup&) = delete;
	VulkanLayoutGroup& operator=(const VulkanLayoutGroup&) = delete;
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return domainIdentity; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return deviceEpoch; }
	[[nodiscard]] bool valid() const noexcept {
		return device && globalsSetLayout && texturesSetLayout && pipelineLayout;
	}

private:
	void reset() noexcept {
		if (device) {
			if (pipelineLayout)
				vkDestroyPipelineLayout(device, pipelineLayout, nullptr);
			if (texturesSetLayout)
				vkDestroyDescriptorSetLayout(device, texturesSetLayout, nullptr);
			if (globalsSetLayout)
				vkDestroyDescriptorSetLayout(device, globalsSetLayout, nullptr);
		}
		device = VK_NULL_HANDLE;
		globalsSetLayout = VK_NULL_HANDLE;
		texturesSetLayout = VK_NULL_HANDLE;
		pipelineLayout = VK_NULL_HANDLE;
	}
};

/** Sole native owner of related pipelines; the registered dependency retains their layout. */
struct VulkanPipelineGroup final {
	std::array<VkPipeline, 3> pipelines{};
	VkDevice device = VK_NULL_HANDLE;
	VkPipelineLayout pipelineLayout = VK_NULL_HANDLE;
	uint64_t domainIdentity = 0, deviceEpoch = 0;
	VulkanPipelineGroup() noexcept = default;
	VulkanPipelineGroup(VkDevice deviceValue, uint64_t domain, uint64_t epoch,
						VkPipelineLayout layout, std::array<VkPipeline, 3> ownedPipelines) noexcept
		: pipelines(ownedPipelines), device(deviceValue), pipelineLayout(layout),
		  domainIdentity(domain), deviceEpoch(epoch) {}
	~VulkanPipelineGroup() noexcept { reset(); }
	VulkanPipelineGroup(VulkanPipelineGroup&& other) noexcept { *this = std::move(other); }
	VulkanPipelineGroup& operator=(VulkanPipelineGroup&& other) noexcept {
		if (this != &other) {
			reset();
			pipelines = std::exchange(other.pipelines, {});
			device = std::exchange(other.device, VK_NULL_HANDLE);
			pipelineLayout = std::exchange(other.pipelineLayout, VK_NULL_HANDLE);
			domainIdentity = std::exchange(other.domainIdentity, 0);
			deviceEpoch = std::exchange(other.deviceEpoch, 0);
		}
		return *this;
	}
	VulkanPipelineGroup(const VulkanPipelineGroup&) = delete;
	VulkanPipelineGroup& operator=(const VulkanPipelineGroup&) = delete;
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return domainIdentity; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return deviceEpoch; }
	[[nodiscard]] bool valid() const noexcept {
		return device && pipelineLayout &&
			   std::all_of(pipelines.begin(), pipelines.end(),
						   [](VkPipeline pipeline) { return pipeline != VK_NULL_HANDLE; });
	}

private:
	void reset() noexcept {
		if (device)
			for (const auto pipeline : pipelines)
				if (pipeline)
					vkDestroyPipeline(device, pipeline, nullptr);
		pipelines = {};
		device = VK_NULL_HANDLE;
		pipelineLayout = VK_NULL_HANDLE;
	}
};

/** Sole native binding-generation owner; storage separately retains exact sampled children. */
struct VulkanBindingGroup final {
	std::vector<VkDescriptorSet> globalsSets;
	std::vector<VkDescriptorSet> textureSets;
	VkDevice device = VK_NULL_HANDLE;
	VkDescriptorPool descriptorPool = VK_NULL_HANDLE;
	uint64_t domainIdentity = 0, deviceEpoch = 0;
	VulkanBindingGroup() noexcept = default;
	VulkanBindingGroup(VkDevice deviceValue, uint64_t domain, uint64_t epoch, VkDescriptorPool pool,
					   std::vector<VkDescriptorSet> globals,
					   std::vector<VkDescriptorSet> textures) noexcept
		: globalsSets(std::move(globals)), textureSets(std::move(textures)), device(deviceValue),
		  descriptorPool(pool), domainIdentity(domain), deviceEpoch(epoch) {}
	~VulkanBindingGroup() noexcept { reset(); }
	VulkanBindingGroup(VulkanBindingGroup&& other) noexcept { *this = std::move(other); }
	VulkanBindingGroup& operator=(VulkanBindingGroup&& other) noexcept {
		if (this != &other) {
			reset();
			globalsSets = std::move(other.globalsSets);
			textureSets = std::move(other.textureSets);
			device = std::exchange(other.device, VK_NULL_HANDLE);
			descriptorPool = std::exchange(other.descriptorPool, VK_NULL_HANDLE);
			domainIdentity = std::exchange(other.domainIdentity, 0);
			deviceEpoch = std::exchange(other.deviceEpoch, 0);
		}
		return *this;
	}
	VulkanBindingGroup(const VulkanBindingGroup&) = delete;
	VulkanBindingGroup& operator=(const VulkanBindingGroup&) = delete;
	[[nodiscard]] uint64_t graphicsDomainIdentity() const noexcept { return domainIdentity; }
	[[nodiscard]] uint64_t graphicsDeviceEpoch() const noexcept { return deviceEpoch; }
	[[nodiscard]] storage::NativeGroupMetadataFacts metadataMemoryFacts() const noexcept {
		return {(globalsSets.size() + textureSets.size()) * sizeof(VkDescriptorSet),
				(globalsSets.capacity() + textureSets.capacity()) * sizeof(VkDescriptorSet)};
	}
	[[nodiscard]] bool valid() const noexcept {
		return device && descriptorPool && !globalsSets.empty() &&
			   globalsSets.size() == textureSets.size();
	}

private:
	void reset() noexcept {
		if (device && descriptorPool)
			vkDestroyDescriptorPool(device, descriptorPool, nullptr);
		descriptorPool = VK_NULL_HANDLE;
		device = VK_NULL_HANDLE;
		globalsSets.clear();
		textureSets.clear();
	}
};

struct VulkanLayoutKey {
	uint32_t textureDescriptorCapacity = 0, shaderInterfaceRevision = 0, pushConstantBytes = 0,
			 descriptorFeatureFlags = 0;
	[[nodiscard]] bool operator==(const VulkanLayoutKey&) const noexcept = default;
};
struct VulkanPipelineKey {
	storage::NativeObjectGroupHandle<VulkanLayoutGroup> layout{};
	uint64_t shaderSetFingerprint = 0;
	VkFormat nativeColorFormat = VK_FORMAT_UNDEFINED;
	uint32_t sampleCount = 1, pipelineStateRevision = 0;
	[[nodiscard]] bool operator==(const VulkanPipelineKey&) const noexcept = default;
};

/** Cold weak-key index. It owns no native payload and cannot authorize native destruction. */
class VulkanRendererResourceCache final {
public:
	template <typename Storage>
	[[nodiscard]] storage::NativeObjectGroupHandle<VulkanLayoutGroup>
	acquireLayout(Storage& storageSystem, const VulkanLayoutKey& key) {
		reserveConfiguredMetadata(storageSystem);
		return acquire(storageSystem, layouts_, key);
	}
	template <typename Storage>
	[[nodiscard]] storage::NativePublishResult<storage::NativeObjectGroupHandle<VulkanLayoutGroup>>
	publishLayout(Storage& storageSystem, const VulkanLayoutKey& key, VulkanLayoutGroup&& candidate,
				  storage::StringId debugName = 0) {
		if (const auto existing = acquireLayout(storageSystem, key))
			return {existing, false};
		if (!candidate.valid() || key.textureDescriptorCapacity == 0)
			throw FlowUiException(
				makeError(ErrorCode::ResourceCreationFailed, ErrorSite::RendererPublishLayout));
		return publish(storageSystem, layouts_, key, std::move(candidate), {}, debugName);
	}
	template <typename Storage>
	[[nodiscard]] storage::NativeObjectGroupHandle<VulkanPipelineGroup>
	acquirePipelines(Storage& storageSystem, const VulkanPipelineKey& key) {
		reserveConfiguredMetadata(storageSystem);
		return acquire(storageSystem, pipelines_, key);
	}
	template <typename Storage>
	[[nodiscard]] storage::NativePublishResult<
		storage::NativeObjectGroupHandle<VulkanPipelineGroup>>
	publishPipelines(Storage& storageSystem, const VulkanPipelineKey& key,
					 VulkanPipelineGroup&& candidate, storage::StringId debugName = 0) {
		if (const auto existing = acquirePipelines(storageSystem, key))
			return {existing, false};
		const auto* layout = storageSystem.nativeGroup(key.layout);
		if (!candidate.valid() || !layout || candidate.pipelineLayout != layout->pipelineLayout ||
			key.sampleCount == 0)
			throw FlowUiException(
				makeError(ErrorCode::ResourceCreationFailed, ErrorSite::RendererPublishPipeline));
		const std::array dependencies{storage::useOf(key.layout)};
		return publish(storageSystem, pipelines_, key, std::move(candidate), dependencies,
					   debugName);
	}
	/** Heap metadata remains provider-owned and is observed separately from registered GPU
	 * ownership. */
	[[nodiscard]] uint64_t metadataLiveBytes() const noexcept {
		return layouts_.size() * sizeof(decltype(layouts_)::value_type) +
			   pipelines_.size() * sizeof(decltype(pipelines_)::value_type);
	}
	[[nodiscard]] uint64_t metadataCapacityBytes() const noexcept {
		return layouts_.capacity() * sizeof(decltype(layouts_)::value_type) +
			   pipelines_.capacity() * sizeof(decltype(pipelines_)::value_type);
	}
	[[nodiscard]] uint64_t metadataObjectCount() const noexcept {
		return layouts_.size() + pipelines_.size();
	}

private:
	template <typename Storage>
	void reserveConfiguredMetadata(const Storage& storageSystem) {
		layouts_.reserve(std::max<uint64_t>(
			layouts_.capacity(),
			storageSystem.initial_memory_capacity(
				::FlowUi::detail::InitialCapacityTarget::storage_renderer_layout_lookup)));
		pipelines_.reserve(std::max<uint64_t>(
			pipelines_.capacity(),
			storageSystem.initial_memory_capacity(
				::FlowUi::detail::InitialCapacityTarget::storage_renderer_pipeline_lookup)));
	}
	template <typename Key, typename Group>
	struct Entry {
		Key key;
		storage::NativeObjectGroupHandle<Group> group;
	};
	std::vector<Entry<VulkanLayoutKey, VulkanLayoutGroup>> layouts_;
	std::vector<Entry<VulkanPipelineKey, VulkanPipelineGroup>> pipelines_;
	template <typename Storage, typename Key, typename Group>
	[[nodiscard]] static storage::NativeObjectGroupHandle<Group>
	acquire(Storage& storageSystem, std::vector<Entry<Key, Group>>& entries, const Key& key) {
		const auto found = std::find_if(entries.begin(), entries.end(),
										[&key](const auto& entry) { return entry.key == key; });
		if (found == entries.end())
			return {};
		auto acquired = storageSystem.acquireNativeGroup(found->group);
		if (!acquired) {
			if (acquired.error().code != ErrorCode::ResourceHandleInvalid)
				throw FlowUiException(acquired.error());
			entries.erase(found);
			return {};
		}
		return *acquired;
	}
	template <typename Storage, typename Key, typename Group>
	[[nodiscard]] static storage::NativePublishResult<storage::NativeObjectGroupHandle<Group>>
	publish(Storage& storageSystem, std::vector<Entry<Key, Group>>& entries, const Key& key,
			Group&& candidate, std::span<const storage::ResourceUse> dependencies,
			storage::StringId debugName) {
		std::erase_if(entries, [&storageSystem](const auto& entry) {
			return storageSystem.nativeGroup(entry.group) == nullptr;
		});
		entries.reserve(entries.size() + 1);
		auto adopted = storageSystem.adoptNativeGroup(std::move(candidate), dependencies,
													  InvalidWindowId, debugName);
		if (!adopted)
			throw FlowUiException(adopted.error());
		entries.emplace_back(Entry<Key, Group>{key, *adopted});
		return {*adopted, true};
	}
};

static_assert(RendererOwnedPayloadConcept<VulkanLayoutGroup> &&
			  storage::NativeObjectGroupDomainConcept<VulkanLayoutGroup>);
static_assert(RendererOwnedPayloadConcept<VulkanPipelineGroup> &&
			  storage::NativeObjectGroupDomainConcept<VulkanPipelineGroup>);
static_assert(RendererOwnedPayloadConcept<VulkanBindingGroup> &&
			  storage::NativeObjectGroupDomainConcept<VulkanBindingGroup>);
} // namespace FlowUi::detail::renderer
