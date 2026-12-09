# Viewports and Vulkan interop

Vulkan publishes its native viewport extension under `FlowUi::vulkan`. Configure FlowUi with `FLOWUI_VIEWPORT_INTEROP=ON`, link `FlowUi::VulkanInterop`, and include `FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp`. Use `ViewPortManager::capabilities()` to observe whether the live window renderer offers native viewports. Use `vulkan::nativeViewportCapabilities()` for the Vulkan modes and limits. [Shared viewport API](../api/viewport_manager.md)

## Record inside managed rendering

`InPass` supplies a begun inherited secondary command buffer and a single-sample color attachment. FlowUi begins and ends rendering and supplies the clear or load. Set the graphics pipeline and dynamic state, then record draw commands. This callback writes a full viewport color using the managed attachment.

```cpp
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"

[[nodiscard]] FlowUi::Result<bool> registerPreview(FlowUi::ViewPortManager& viewports) noexcept {
    const FlowUi::NativeViewportUiSettings ui{
        .pixelExtent = {320, 180}, .sizingPolicy = FlowUi::ViewportSizingPolicy::FixedPixels};
    return FlowUi::vulkan::createNativeViewport(viewports, "scene/preview", ui, {},
        [](const FlowUi::vulkan::InPassContext& frame) noexcept -> FlowUi::Status {
            VkClearAttachment color{};
            color.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            color.clearValue.color = {{0.125f, 0.25f, 0.5f, 1.0f}};
            const VkClearRect area{.rect = {.extent = frame.target.extent}, .layerCount = 1};
            vkCmdClearAttachments(frame.commandBuffer, 1, &color, 1, &area);
            return {};
        });
}
```

During the UI build, resolve `viewports.getTexture("scene/preview")`, pass the checked value to `ui.imageData()`, and use the returned pointer as the image data in a Clay element. An emitted image supplies production demand. For an explicit hidden job, obtain the producer's `imageSource()` and pass it to `requestProduction()`. Poll the production ticket while the App advances, then release it. [Viewport manager and production API](../api/viewport_manager.md)

## Record your own rendering scopes

`SeparatePass` supplies a begun primary command buffer outside rendering and a writable scope on the managed output image. With `OutputContents::Discard`, the application defines the full output. The provider handles dependencies on previous use and skips its clear/load pass. Open and close your own rendering scopes. Return the actual final layout, stages and access for the managed output. The supported exits include a color-attachment write and an explicitly requested transfer-destination write. The target supplied to the callback names the actual extent, format, sample count and generation for this attempt.

App-created depth, meshes, pipelines, descriptors, and scratch images stay in the app's ownership. The app supplies their barriers, layout transitions and destruction. A compatible user pipeline may be reused across extent changes. Rebuild extent-dependent images for the new target and keep the old allocations alive through all of their uses. [Vulkan 3D demo](../../tests/demo/NativeViewportDemo.cpp)

## Borrow library resources and retire app objects

`vulkan::getNativeResources()` returns a checked borrow of the instance, physical device, logical device, allocator and enabled facts. FlowUi controls its command buffers, queues, presentation and root destruction. A raw callback cannot reenter an App frame or mutate a manager during the admitted attempt. Use the owning manager when removing a library allocation or publication.

Use the preparation overload of `createNativeViewport()` to borrow managed inputs. `sampledImage(key)` resolves a required ready image. `trySampledImage(key)` lets the application handle absence explicitly. `sampledFontAtlas()` and `sampledFontGlyph()` use the captured atlas publication. `sampledViewport(source)` resolves the exact source generation and requires the edge in `NativeViewportUiSettings::inputs`. The sampled input grants fragment reads during the attempt. FlowUi retains the backing it supplied through execution. Resolve the borrow once per consuming attempt, even if an app-owned descriptor can be reused. Keep that descriptor immutable until its own uses retire.

If a callback uses app objects that may need early retirement, call `retainNativeUse(app, frame.useReceipt)` once per attempt and associate the receipt with the app allocations. Observe it with `pollNativeUse()`. A completed use and a proven discarded attempt both permit retiring that attempt's interest. Accepted and uncertain work still needs retention. Release the observation with `releaseNativeUse()` after the app has finished with it. For an immutable scene, `detachNativeViewport()` and `pollNativeRetirement()` give a conservative way to stop future work and observe when that producer generation has retired.

Register a device-scoped cleanup action with `registerNativeCleanup()` before creating app Vulkan children. The action destroys app-owned objects while the device and allocator are live. `shutdownApplication()` supplies a checked shutdown path. A cleanup error leaves the App stopped with its roots available for a retry. Device loss permits destruction only after authorized terminal cleanup. Rebuild app objects for a new epoch from CPU state. [Vulkan native use API](../../include/FlowUi/Public/Providers/renderer/vulkan/NativeUse.hpp)

Existing Vulkan-only code that uses registered object groups can migrate through `vulkan::createLegacyNativeViewport()`. That adapter preserves its original adoption contract. New registrations use `vulkan::createNativeViewport()` and app-owned retirement.
