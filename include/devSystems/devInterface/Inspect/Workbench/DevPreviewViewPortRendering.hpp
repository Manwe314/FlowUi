#pragma once
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#if FLOW_UI_DEV_MODE
#include "FlowUi/Public/Core/application/App.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "devSystems/DevAppIntegration.hpp"
#include <memory>
namespace FlowUi::devSystems {
namespace interface_elements {
struct DevPreviewState;
}
/** Create the common, linear-premultiplied preview target once. */
[[nodiscard]] Result<bool> ensureDevPreviewViewport(ViewPortManager& viewports,
													std::string_view key) noexcept;
/** Replays retained semantic pixels through the selected renderer's common viewport contract. */
class DevPreviewViewPortRenderer {
public:
	DevPreviewViewPortRenderer();
	~DevPreviewViewPortRenderer();
	DevPreviewViewPortRenderer(const DevPreviewViewPortRenderer&) = delete;
	DevPreviewViewPortRenderer& operator=(const DevPreviewViewPortRenderer&) = delete;
	/** Transform an immutable captured publication without re-running text layout. */
	[[nodiscard]] Status prepare(CommonViewportContext& context,
								 interface_elements::DevPreviewState& state,
								 const DevUiReplaySource& replay) noexcept;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};
} // namespace FlowUi::devSystems
#endif
