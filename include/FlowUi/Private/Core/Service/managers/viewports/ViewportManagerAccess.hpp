#pragma once

#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"

namespace FlowUi::detail::renderer {
/** Internal selected-role access without naming a concrete renderer in the public facade. */
struct ViewportManagerAccess {
	[[nodiscard]] static ActiveViewportController* registry(ViewPortManager& viewports) noexcept {
		return viewports.controller_;
	}
	[[nodiscard]] static const ActiveViewportController* registry(const ViewPortManager& viewports) noexcept {
		return viewports.controller_;
	}
	/** Install a provider binding and its shared output in a single registry transaction. */
	[[nodiscard]] static Result<bool>
	registerNative(ViewPortManager& viewports, ResourceKey key, const ViewPortCreateInfo& info,
				   const ViewportOutputConfiguration& output, NativeViewportBinding binding) noexcept;
	static void commit(ViewPortManager& viewports, uint64_t frameEpoch) noexcept {
		viewports.commitFrameLayouts(frameEpoch);
	}
	[[nodiscard]] static bool hasPendingProduction(const ViewPortManager& viewports) noexcept {
		return viewports.hasPendingProduction();
	}
	[[nodiscard]] static bool selectOffscreenProduction(ViewPortManager& viewports) noexcept {
		return viewports.selectOffscreenProduction();
	}
	static void finishOffscreenProduction(ViewPortManager& viewports) noexcept {
		viewports.finishOffscreenProduction();
	}
	static void commitProduction(ViewPortManager& viewports, uint64_t frameEpoch,
								 const storage::SubmissionToken& receipt) noexcept {
		viewports.commitProduction(frameEpoch, receipt);
	}
	static void failProduction(ViewPortManager& viewports, uint64_t frameEpoch,
							   FlowUiError error) noexcept {
		viewports.failProduction(frameEpoch, error);
	}
	static void initialize(ViewPortManager& viewports, storage::StorageBinding& binding,
						   ActiveDeviceContext& context, WindowId window, uint32_t frames,
						   MissingVisualPolicy policy) {
		viewports.init(binding, context, window, frames, policy);
	}
	static void beginFrame(ViewPortManager& viewports, ActiveDeviceContext& context,
						   uint32_t frameSlot) {
		viewports.onFrameStart(context, frameSlot);
	}
	static void destroy(ViewPortManager& viewports, ActiveDeviceContext& context) {
		viewports.destroyDrained(context);
	}
	static void prepareTargets(ViewPortManager& viewports, Clay_RenderCommandArray& commands,
							   float scaleX, float scaleY, LogicalExtent2D hostExtent = {},
							   uint64_t offscreenEpoch = 0) {
		viewports.prepareFrameTargets(commands, scaleX, scaleY, hostExtent, offscreenEpoch);
	}
	[[nodiscard]] static std::span<const TextureHandle>
	prepareCommon(ViewPortManager& viewports, const storage::FrameToken& frame,
				  const manager_storage::FontFrameView& fonts, ImageManager& images,
					  IconManager* icons, text::TextLayoutService* textLayout = nullptr) {
		return viewports.prepareCommonFrame(frame, fonts, images, icons, textLayout);
	}
	static void encodeCommon(ViewPortManager& viewports, const storage::FrameToken& frame) {
		viewports.encodeCommonFrame(frame);
	}
	static void record(ViewPortManager& viewports, ActiveDeviceContext& context,
					   ActiveCommandBuffer commands, uint32_t frameSlot
#if FLOWUI_CONFIG_DEV_MODE
					   ,
					   devSystems::DevTimingRecorder* timing,
					   devSystems::GpuTimingCommandContext* gpuTiming
#endif
	) {
		viewports.recordFramePasses(context, commands, frameSlot
#if FLOWUI_CONFIG_DEV_MODE
									,
									timing, gpuTiming
#endif
		);
	}
	static void cancel(ViewPortManager& viewports, uint64_t frameEpoch) noexcept {
		viewports.cancelFrameLayouts(frameEpoch);
	}
};
} // namespace FlowUi::detail::renderer
