#pragma once

namespace FlowUi {
struct ViewPortRenderContext;
struct ViewPortVulkanInterop;
struct VulkanViewportCreateInfo;
class VulkanViewportProducer;
using NativeViewportInterop = ViewPortVulkanInterop;
using NativeViewportCreateInfo = VulkanViewportCreateInfo;
using NativeViewportProducer = VulkanViewportProducer;
} // namespace FlowUi
