#pragma once

#include "FlowUi/Private/Providers/renderer/vulkan/VulkanOptions.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

namespace FlowUi::detail::renderer {

/** Validate typed startup options without accessing the native platform or Vulkan device. */
[[nodiscard]] Status validateVulkanOptions(const vulkan::Options& options) noexcept;

} // namespace FlowUi::detail::renderer
