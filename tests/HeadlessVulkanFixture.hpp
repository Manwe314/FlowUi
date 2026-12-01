#pragma once

#include <stdexcept>
#include <string>

#include "FlowUi/Private/renderer/RendererTransferTypes.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/renderer/providers/vulkan/vulkanStorageBridge/VulkanResourceOps.hpp"

namespace FlowUi::test {

class VulkanUnavailable final : public std::runtime_error {
public:
	using std::runtime_error::runtime_error;
};

class HeadlessVulkanFixture {
public:
	explicit HeadlessVulkanFixture(bool rendererFeatures = false);
	~HeadlessVulkanFixture();

	HeadlessVulkanFixture(const HeadlessVulkanFixture&) = delete;
	HeadlessVulkanFixture& operator=(const HeadlessVulkanFixture&) = delete;

	[[nodiscard]] VulkanContext& context() noexcept { return context_; }
	[[nodiscard]] detail::renderer::VulkanResourceOps& resourceOps() noexcept {
		return resourceOps_;
	}
	template <typename Storage>
	void configureStorage(Storage& storage) noexcept {
		storage.setTransferExecutor({this, &executeTransfer});
	}
	[[nodiscard]] const std::string& deviceName() const noexcept { return deviceName_; }
	[[nodiscard]] bool hasNonCoherentHostVisibleMemory() const noexcept {
		return hasNonCoherentHostVisibleMemory_;
	}

private:
	static detail::renderer::TransferExecutionResult
	executeTransfer(void* owner, detail::renderer::VulkanTransferPayload& transfer,
					detail::storage::SubmissionToken submission) noexcept;
	void create(bool rendererFeatures);
	void reset() noexcept;

	VulkanContext context_{};
	detail::renderer::VulkanResourceOps resourceOps_{context_};
	std::string deviceName_;
	bool hasNonCoherentHostVisibleMemory_ = false;
};

} // namespace FlowUi::test
