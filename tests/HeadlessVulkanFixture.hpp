#pragma once

#include <stdexcept>
#include <string>

#include "FlowUi/Private/Contracts/renderer/RendererTransferTypes.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "FlowUi/Private/Providers/renderer/vulkan/vulkanStorageBridge/VulkanResourceOps.hpp"
#include "StorageTerminalCleanup.hpp"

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
	/** Quiesce storage before idling the actual fixture device and disposing its children. */
	template <typename Storage>
	[[nodiscard]] Status shutdownStorage(Storage& storage) noexcept {
		return disposeStorageAfterRetirement(
			storage, this, [this]() noexcept -> Result<detail::renderer::TerminalDisposition> {
				if (context_.device == VK_NULL_HANDLE)
					return detail::renderer::TerminalDisposition::NoNativeWork;
				const VkResult retired = vkDeviceWaitIdle(context_.device);
				context_.observeNativeResult(retired);
				if (retired == VK_ERROR_DEVICE_LOST)
					return detail::renderer::TerminalDisposition::DeviceLost;
				if (retired != VK_SUCCESS)
					return unexpectedError(makeError(ErrorCode::VulkanNativeCallFailed,
													 ErrorSite::StorageShutdown, InvalidWindowId, 0,
													 static_cast<uint32_t>(retired)));
				return detail::renderer::TerminalDisposition::Drained;
			});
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
