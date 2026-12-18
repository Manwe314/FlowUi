#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include "devSystems/DevAppIntegration.hpp"
#include <memory>
namespace FlowUi::devSystems {
/** Hold the exact accepted source until the deferred preview preparation consumes it. */
struct DevPreviewViewportPayload {
	DevUiReplaySource replay{};
};

/** Replays retained semantic pixels through the selected renderer's common viewport contract. */
class DevPreviewViewPortRenderer {
public:
	DevPreviewViewPortRenderer();
	~DevPreviewViewPortRenderer();
	DevPreviewViewPortRenderer(const DevPreviewViewPortRenderer&) = delete;
	DevPreviewViewPortRenderer& operator=(const DevPreviewViewPortRenderer&) = delete;
	/** Create the common, linear-premultiplied preview target once. */
	[[nodiscard]] static Result<CommonViewportHandle<DevPreviewViewportPayload>> ensure(
		ViewPortManager& viewports, ResourceKey key,
		const std::shared_ptr<DevPreviewViewPortRenderer>& renderer) noexcept;
	/** Transform an immutable captured publication without re-running text layout. */
	[[nodiscard]] Result<std::span<const ViewportPrimitive>>
	prepare(ViewportContext& context, const DevPreviewViewportPayload& payload) noexcept;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};
} // namespace FlowUi::devSystems
#endif
