#pragma once

struct VulkanContext;
struct VulkanUiRenderer;
struct VkCommandBuffer_T;
namespace FlowUi::detail::manager_storage {
class ViewportStorageController;
}
namespace FlowUi::detail::renderer {
using ActiveViewportController = manager_storage::ViewportStorageController;
using ActiveDeviceContext = ::VulkanContext;
using ActiveUiEncoder = ::VulkanUiRenderer;
using ActiveCommandBuffer = ::VkCommandBuffer_T*;
} // namespace FlowUi::detail::renderer
