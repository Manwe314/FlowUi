# Viewports and Vulkan interop

Vulkan publishes its native viewport extension under `FlowUi::vulkan`. Configure FlowUi with `FLOWUI_VIEWPORT_INTEROP=ON`, link `FlowUi::VulkanInterop`, and include `FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp`. In a shared source file, guard Vulkan interop code with `#if FLOWUI_CONFIG_RENDERER_VULKAN && FLOWUI_CONFIG_VIEWPORT_INTEROP`. Use `ViewPortManager::capabilities()` to observe whether the live window renderer offers native viewports. Use `vulkan::nativeViewportCapabilities()` for the Vulkan modes and limits. [Shared viewport API](docs/api/viewport_manager.md)

## Record inside managed rendering

`InPass` supplies a begun inherited secondary command buffer and a single-sample color attachment. FlowUi begins and ends rendering and supplies the clear or load. Set the graphics pipeline and dynamic state, then record draw commands. This callback writes a full viewport color using the managed attachment. Combine the two code blocks below in one C++23 source file.

```cpp
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <variant>
#include "FlowUi/Public/Providers/renderer/vulkan/Viewport.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"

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

During the UI build, resolve `viewports.getTexture("scene/preview")`, pass the checked value to `ui.imageData()`, and use the returned pointer as the image data in a Clay element. An emitted image supplies production demand. Register once in setup, then draw from the builder that receives the live window’s `ui`.

```cpp
int main() {
    FlowUi::AppConfig config{};
    const auto outcome = FlowUi::run(config,
        [](FlowUi::AppService& app, FlowUi::UiManager& ui) {
            auto& viewports = FlowUi::ValueOrThrow(app.viewPorts(ui.windowId())).get();
            const auto texture = FlowUi::ValueOrThrow(viewports.getTexture("scene/preview"));
            Clay_ElementDeclaration preview{};
            preview.layout.sizing = {.width = CLAY_SIZING_FIXED(320), .height = CLAY_SIZING_FIXED(180)};
            preview.image.imageData = ui.imageData(texture);
            CLAY(ui.toClaySID("preview"), preview) {}
        },
        [](FlowUi::AppService& app) {
            auto& viewports = FlowUi::ValueOrThrow(app.viewPorts(app.mainWindowId())).get();
            const auto registration = registerPreview(viewports);
            if (!registration) throw FlowUi::FlowUiException(registration.error());
        });
    if (std::holds_alternative<FlowUi::RunRejected>(outcome)) return 1;
    if (const auto* completed = std::get_if<FlowUi::RunCompleted>(&outcome)) {
        return completed->terminalStatus ? 0 : 1;
    }
    return 0;
}
```

For an explicit hidden job, obtain the producer's `imageSource()` and pass it to `requestProduction()`. Poll the production ticket while the App advances, then release it. [Viewport manager and production API](docs/api/viewport_manager.md)

## Record your own rendering scopes

`SeparatePass` supplies a begun primary command buffer outside rendering and a writable scope on the managed output image. With `OutputContents::Discard`, the application defines the full output. The provider handles dependencies on previous use and skips its clear/load pass. Open and close your own rendering scopes. Return the actual final layout, stages and access for the managed output. The supported exits include a color-attachment write and an explicitly requested transfer-destination write. The target supplied to the callback names the actual extent, format, sample count and generation for this attempt.

App-created depth, meshes, pipelines, descriptors, and scratch images stay in the app's ownership. The app supplies their barriers, layout transitions and destruction. A compatible user pipeline may be reused across extent changes. Rebuild extent-dependent images for the new target and keep the old allocations alive through all of their uses. See the [native viewport ownership checks](tests/cases/render/Native.cpp).

## Borrow library resources and retire app objects

`vulkan::getNativeResources()` returns a checked borrow of the instance, physical device, logical device, allocator and enabled facts. FlowUi controls its command buffers, queues, presentation and root destruction. A raw callback cannot reenter an App frame or mutate a manager during the admitted attempt. Use the owning manager when removing a library allocation or publication.

Use the preparation overload of `createNativeViewport()` to borrow managed inputs. `sampledImage(key)` resolves a required ready image. `trySampledImage(key)` lets the application handle absence explicitly. `sampledFontAtlas()` and `sampledFontGlyph()` use the captured atlas publication. `sampledViewport(source)` resolves the exact source generation and requires the edge in `NativeViewportUiSettings::inputs`. The sampled input grants fragment reads during the attempt. FlowUi retains the backing it supplied through execution. Resolve the borrow once per consuming attempt, even if an app-owned descriptor can be reused. Keep that descriptor immutable until its own uses retire.

If a callback uses app objects that may need early retirement, call `retainNativeUse(app, frame.useReceipt)` once per attempt and associate the receipt with the app allocations. Observe it with `pollNativeUse()`. Before reclaiming an object, check `NativeUseSnapshot::retired()` for every attempt that references it. Completed and discarded attempts permit retirement, as does explicit terminal cleanup authorization. Pending, accepted and uncertain work still requires retention. Release the observation with `releaseNativeUse()` after the app has finished with it. For an immutable scene, `detachNativeViewport()` and `pollNativeRetirement()` give a conservative way to stop future work and observe when that producer generation has retired.

The clear example creates no app-owned Vulkan objects. Before creating any, register a device-scoped cleanup action with `vulkan::registerNativeCleanup(app, {&state, release})` and check the returned registration. The [native runtime test](tests/cases/runtime/NativeRuntime.cpp) passes its evidence object as the context and verifies the roots are still live when its callback runs.

Keep the context, callback code and records of live children available through cleanup or successful unregistration. The `FlowUi::Status release(void* context) noexcept` callback destroys the remaining app-owned children while the device and allocator are live. Device loss permits destruction only after authorized terminal cleanup. Rebuild app objects for a new epoch from CPU state.

To stop programmatically, check `app.requestStop()`. The runtime manages retirement. `RunCompleted` arrives after destruction, so inspect its terminal status there. A `RunRejected` means launch failed immediately. On a callback-driven host, `RunAccepted` means dispatch must continue and borrowed state must survive through retirement. See the [Vulkan native use API](include/FlowUi/Public/Providers/renderer/vulkan/NativeUse.hpp).

Existing Vulkan-only code that uses registered object groups can migrate through `vulkan::createLegacyNativeViewport()`. That adapter preserves its original adoption contract. New registrations use `vulkan::createNativeViewport()` and app-owned retirement.
