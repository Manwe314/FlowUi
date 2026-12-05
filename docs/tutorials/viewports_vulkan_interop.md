# Viewports and Vulkan interop

Use the [common viewport API](docs/api/viewport_manager.md) for renderer-independent commands. This tutorial covers code that records Vulkan commands directly into a managed viewport. FlowUi owns submission, output images and synchronization; callbacks borrow their recording scope.

Build the library with `FLOWUI_VIEWPORT_INTEROP=ON`, link the installed `FlowUi::VulkanInterop` target, and include:

```cpp
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
```

The explicit header diagnoses disabled interop or a different selected renderer before including the Vulkan SDK. Ordinary App/common viewport headers remain SDK-free.

## InPass: record inside managed rendering

`InPass` receives a begun inherited secondary command buffer. The following callback clears the managed output red without creating any additional native assets:

```cpp
struct RedPreview {
    [[nodiscard]] FlowUi::Status
    operator()(const FlowUi::ViewPortRenderContext& context) noexcept {
        VkClearAttachment attachment{};
        attachment.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        attachment.clearValue.color = {{1, 0, 0, 1}};
        const VkClearRect rectangle{
            .rect = {.extent = context.extent},
            .baseArrayLayer = 0,
            .layerCount = 1};
        vkCmdClearAttachments(context.commandBuffer, 1, &attachment, 1, &rectangle);
        return {};
    }
};
static_assert(FlowUi::VulkanInPassCallbackConcept<RedPreview>);

[[nodiscard]] FlowUi::Result<bool>
registerRedPreview(FlowUi::ViewPortManager& manager) noexcept {
    const FlowUi::VulkanViewportCreateInfo info{
        .common = {.pixelExtent = {256, 256},
                   .sizingPolicy = FlowUi::ViewportSizingPolicy::FixedPixels},
        .mode = FlowUi::VulkanViewportMode::InPass};
    return manager.createNativeViewPort(
        FlowUi::ResourceKey{"scene/red"}, info, RedPreview{});
}
```

Do not begin/end the supplied secondary buffer, begin/end rendering, submit work, or destroy borrowed handles. A draw callback can bind compatible pipelines and issue graphics draws within the inherited scope. The default output is RGBA8 UNORM containing linear-premultiplied RGBA. Native shaders must write that representation; an sRGB attachment format applies storage encoding after linear blending. Color textures imported for UI sampling must also decode to linear-premultiplied values. Clear colors are linear-premultiplied floats.

## SeparatePass: record outside rendering

`SeparatePass` receives a begun primary command buffer outside a rendering scope. FlowUi initializes the managed output, then the callback may record multiple passes or permitted copies/transitions. Return the exact final output layout, stage and access boundary. Declare any additional output usage before target allocation.

This callback transitions the output, clears it green, and declares its final transfer boundary:

```cpp
struct GreenPreview {
    [[nodiscard]] FlowUi::Result<FlowUi::VulkanViewportPassResult>
    operator()(FlowUi::VulkanSeparatePassContext& context) noexcept {
        VkImageMemoryBarrier dependency{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        dependency.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        dependency.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        dependency.oldLayout = context.initialLayout;
        dependency.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        dependency.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        dependency.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        dependency.image = context.outputImage;
        dependency.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vkCmdPipelineBarrier(context.commandBuffer,
            VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
            VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &dependency);
        const VkClearColorValue green{{0, 1, 0, 1}};
        vkCmdClearColorImage(context.commandBuffer, context.outputImage,
            dependency.newLayout, &green, 1, &dependency.subresourceRange);
        return FlowUi::VulkanViewportPassResult{
            .finalLayout = dependency.newLayout,
            .finalStages = VK_PIPELINE_STAGE_TRANSFER_BIT,
            .finalAccess = VK_ACCESS_TRANSFER_WRITE_BIT};
    }
};
static_assert(FlowUi::VulkanSeparatePassCallbackConcept<GreenPreview>);

[[nodiscard]] FlowUi::Result<bool>
registerGreenPreview(FlowUi::ViewPortManager& manager) noexcept {
    const FlowUi::VulkanViewportCreateInfo info{
        .common = {.pixelExtent = {256, 256},
                   .sizingPolicy = FlowUi::ViewportSizingPolicy::FixedPixels},
        .mode = FlowUi::VulkanViewportMode::SeparatePass,
        .outputUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT};
    return manager.createNativeViewPort(
        FlowUi::ResourceKey{"scene/green"}, info, GreenPreview{});
}
```

FlowUi transitions the successful result to its sampling boundary before UI composition. It commits layout/content journals only after native submission is accepted. Callback failure discards the entire unsubmitted attempt, including a recorded primary prefix; it does not pretend that native commands ran or that old output satisfies the failed frame.

## Resources and ownership

`getVulkanInterop()` returns a checked borrowed reference to the selected device/queue/allocator roots. It also reports the actual enabled core features, dynamic rendering/nonuniform-indexing flags, queue flags, graphics domain identity and device epoch. Supported physical-device features alone do not imply that a feature was enabled on the logical device.

Additional pipelines, descriptors, mesh buffers, scratch images or private command assets must belong to registered native object groups. Use the public [native resource authority](include/FlowUi/Public/Contracts/renderer/NativeViewportResources.hpp), unique ownership and `useOf(owner.handle())` identities resolved by argument-dependent lookup; never reconstruct a group identity from only its numeric registration. Direct and dependency uses are captured before sealing. Releasing the CPU package does not destroy graphics assets still referenced by accepted work.

A uniquely owned advanced producer implements the exact `prepare`, `describeUses`, `describeAccesses`, mode-specific `record`, and `release` contract. Preparation may allocate, adopt groups and borrow prepared handles. Recording uses frozen declarations and performs no registration/storage growth. Release reasons distinguish failed registration, removal and teardown; native destruction remains subject to storage completion proof.

Range declarations identify an owning group plus explicit buffer byte ranges or image aspects/mips/layers and initial/recording/final states. FlowUi validates provenance, bounds, stages/layouts and conflicts, retains the owners, and emits boundary barriers. Overlapping writes require a declared producer dependency. Disjoint or identical range partitions are supported; overlapping unequal partitions reject explicitly. App-shared groups support reads with an unchanged boundary; cross-window writes and unsupported queue transfers reject.

An external borrowed image additionally requires retained ownership and mutation exclusion. The supported import profile is read-only, same-device and same-queue with an unchanged returned boundary. FlowUi does not destroy borrowed handles as owned images.

## Compose and schedule

Reacquire `manager.getTexture(key)` while constructing each frame and pass its checked `TextureRef` through `UiManager::imageData()` into a Clay image. UI demand schedules the producer; fixed output size and logical UI display size can differ. For native producer dependencies, declare the source in the common input set before using the supplied prepared input views.

`requestProduction()` also schedules a native producer and its dependencies while windows are hidden/minimized. It uses independent accounted jobs without acquiring or presenting a swapchain image. Polling/capture alone never schedules a producer. Completion comes from an exact execution proof.

With `clearEveryFrame=false`, each physical frame slot is cleared on its first use and preserves its own prior content afterward. Its content revision remains tied to those pixels. Do not assume that loading slot 0 retrieves the latest pixels produced in slot 1.

## Startup options

Native startup requirements are separate from viewport exposure:

```cpp
#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"

[[nodiscard]] FlowUi::Result<FlowUi::App>
createNativeApplication(const FlowUi::AppConfig& configuration) noexcept {
    FlowUi::vulkan::Options options{};
    options.requiredFeatures.samplerAnisotropy = VK_TRUE;
    return FlowUi::vulkan::makeApplication(configuration, options);
}
```

Unsupported requirements fail explicitly. These options own their strings/features and do not borrow a caller feature chain. The explicit configuration API remains available for Vulkan-selected builds with viewport interop disabled.

Native producers are registered with `createNativeViewPort()`. Callbacks must be `noexcept` and return the exact result type: `Status` for in-pass recording or `Result<VulkanViewportPassResult>` for separate-pass recording. Public App frame methods report failures through `Status`. `ViewPortCreateInfo` contains common semantic settings; native format/mode/usage belong to `VulkanViewportCreateInfo`, with common fields in its `common` member. `getSize()` returns `PixelExtent`.
