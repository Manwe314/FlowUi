#pragma once

#include "FlowUi/Private/ApiBoundary.hpp"
#include "FlowUi/Private/renderer/RendererNativeFwd.hpp"
#include "FlowUi/Public/BuildConfig.hpp"
#include "FlowUi/Public/ViewportTypes.hpp"
#include "FlowUi/Public/errorManagement/ErrorPolicy.hpp"
#include "FlowUi/Public/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/interop/NativeViewportFwd.hpp"

#include <array>
#include <clay.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <string_view>
#include <utility>

namespace FlowUi {
class App;
class ImageManager;
class IconManager;
namespace detail::storage {
class StorageBinding;
struct FrameToken;
struct PreparedTextureBindings;
struct SubmissionToken;
} // namespace detail::storage
namespace detail::manager_storage {
struct ViewportFacadeState;
struct FontFrameView;
} // namespace detail::manager_storage
namespace detail::renderer {
struct ViewportManagerAccess;
}
namespace devSystems {
class DevTimingRecorder;
class MemorySampleSink;
struct GpuTimingCommandContext;
} // namespace devSystems

/** Window-local offscreen producer. Resource identities remain owned by the manager and storage. */
class ViewPort {
public:
	/** Borrow the registration key until removal. */
	[[nodiscard]] std::string_view getKey() const noexcept;
	/** Whether a nonempty output target is available. */
	[[nodiscard]] bool hasValidSize() const noexcept;
	/** Observe the selected output dimensions in framebuffer pixels. */
	[[nodiscard]] PixelExtent getSize() const noexcept;
	/** Borrow the logical output publication for this frame. */
	[[nodiscard]] TextureRef textureRef() const noexcept;
	/** Export the producer identity for a declared viewport dependency. */
	[[nodiscard]] ViewportImageSource imageSource() const noexcept;
	/** Observe effective logical coordinates, output dimensions and camera revision. */
	[[nodiscard]] ViewportMetrics metrics() const noexcept;
	/** Map an image-element-local pointer into this camera, including fit/crop and outside state.
	 */
	[[nodiscard]] Result<ViewportInputPosition>
	mapInput(Point2D position, LogicalExtent2D imageElementExtent, TextureFitMode fit,
			 Point2D uiToPixelScale = {1, 1}) const noexcept;
	/** Transactionally publish an owned common preparation callback, including move-only captures.
	 */
	template <CommonViewportCallbackConcept Callback>
	[[nodiscard]] Status setPrepareCallback(Callback&& callback) noexcept {
		try {
			return setPrepareCallbackOwned(detail::renderer::OwnedCommonViewportCallback::create(
				std::forward<Callback>(callback)));
		} catch (...) {
			return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportConfigure));
		}
	}
	/** Stop producing common commands while retaining the output registration. */
	[[nodiscard]] Status clearPrepareCallback() noexcept;
	/** Whether a common preparation callback is installed. */
	[[nodiscard]] bool hasPrepareCallback() const noexcept;
	/** Publish a camera snapshot for subsequent preparation attempts. */
	[[nodiscard]] Status setView(const ViewportView& view) noexcept;
	/** Publish an explicit logical extent, or zero dimensions to follow output pixels. */
	[[nodiscard]] Status setLogicalExtent(LogicalExtent2D extent) noexcept;
	/** Transactionally replace common producer dependencies; stale, foreign, cyclic and self edges
	 * are rejected. */
	[[nodiscard]] Status setInputs(ViewportInputSet inputs) noexcept;
	/** Publish the premultiplied-linear clear color. */
	[[nodiscard]] Status setClearColor(float red, float green, float blue, float alpha);
	/** Observe the clear color. */
	[[nodiscard]] std::array<float, 4> clearColor() const noexcept;
	/** Configure clearing of subsequent native passes. Common outputs always clear and replay. */
	[[nodiscard]] Status setClearEveryFrame(bool enabled);
	/** Observe the configured native clear policy. */
	[[nodiscard]] bool clearEveryFrame() const noexcept;

private:
	friend class ViewPortManager;
	[[nodiscard]] Status
	setPrepareCallbackOwned(detail::renderer::OwnedCommonViewportCallback&& callback) noexcept;
	detail::manager_storage::ViewportFacadeState* state_ = nullptr;
};

/** Registry and scheduling facade for common and selected-native viewport producers. */
class ViewPortManager {
public:
#if FLOW_UI_DEV_MODE
	/** Borrowed producer/capture observations; reading does not schedule production. */
	struct DevViewportView {
		std::string_view key{};
		TextureHandle capture_texture{};
		uint64_t generation = 0;
		uint64_t captured_frame = 0, captured_generation = 0, captured_submission = 0;
		uint32_t width = 0, height = 0;
		uint32_t captured_width = 0, captured_height = 0;
		PixelFormat format{}, captured_format{};
		bool has_callback = false, clear_every_frame = true;
		bool capture_supported = false, capture_pending = false, capture_failed = false;
	};
	/** Synchronous borrowed observation; false stops visiting without scheduling a render. */
	using DevViewportVisitor = bool (*)(void*, const DevViewportView&);
	/** Visit producer/capture metadata; views remain borrowed only during each callback. */
	[[nodiscard]] Result<bool> visitDevViewports(void* target,
												 DevViewportVisitor visitor) const noexcept;
	/** Request an immutable copy on a subsequent natural render; unsupported providers return an
	 * error. */
	[[nodiscard]] Status request_dev_capture(std::string_view key) noexcept;
	/** Release an observation cache while preserving its source producer. */
	void release_dev_capture(std::string_view key) noexcept;
	/** Retain an exact completed capture publication with its registered storage lifetime. */
	[[nodiscard]] Result<TextureHandle> retain_dev_capture(std::string_view key,
														   TextureHandle expectedCapture) noexcept;
#endif
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	/** Append borrowed observational memory accounting. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
#endif
	/** Create a common viewport using FollowLargestUiUse, EveryReferencedFrame and ClearAndReplay.
	 */
	[[nodiscard]] Result<bool> create(std::string_view key,
									  const ViewPortCreateInfo& createInfo = {}) noexcept;
	/** Create a common viewport in this manager's resource domain and window scope. */
	[[nodiscard]] Result<bool> create(ResourceKey key,
									  const ViewPortCreateInfo& createInfo = {}) noexcept;
	/** Atomically register a complete common producer; failed ownership/allocation leaves no
	 * registration. */
	template <CommonViewportCallbackConcept Callback>
	[[nodiscard]] Result<bool> create(ResourceKey key, const ViewPortCreateInfo& info,
									  Callback&& callback) noexcept {
		try {
			return createInternal(key, info, nullptr,
								  detail::renderer::OwnedCommonViewportCallback::create(
									  std::forward<Callback>(callback)));
		} catch (...) {
			return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
		}
	}
	template <CommonViewportCallbackConcept Callback>
	[[nodiscard]] Result<bool> create(std::string_view key, const ViewPortCreateInfo& info,
									  Callback&& callback) noexcept {
		return create(ResourceKey{.name = key}, info, std::forward<Callback>(callback));
	}

#if FLOWUI_VIEWPORT_INTEROP
	/** Create a selected-native viewport. Include the selected explicit interop extension to define
	 * the adapter. */
	template <typename Producer>
	[[nodiscard]] Result<bool> createNativeViewPort(ResourceKey key,
													const NativeViewportCreateInfo& info,
													Producer&& producer) noexcept;
#endif
	/** Remove a producer and retire its registered output resources. */
	[[nodiscard]] Result<bool> remove(std::string_view key) noexcept;
	[[nodiscard]] Result<bool> remove(ResourceKey key) noexcept;
	/** Check a window-local registration. */
	[[nodiscard]] Result<bool> contains(std::string_view key) const noexcept;
	[[nodiscard]] Result<bool> contains(ResourceKey key) const noexcept;
	/** Borrow a facade until removal; absent registrations produce a null pointer. */
	[[nodiscard]] Result<ViewPort*> getViewPort(std::string_view key) noexcept;
	[[nodiscard]] Result<ViewPort*> getViewPort(ResourceKey key) noexcept;
	[[nodiscard]] Result<const ViewPort*> getViewPort(std::string_view key) const noexcept;
	[[nodiscard]] Result<const ViewPort*> getViewPort(ResourceKey key) const noexcept;
	/** Resolve this producer's logical publication for the current frame. */
	[[nodiscard]] Result<TextureRef> getTexture(std::string_view key) const noexcept;
	[[nodiscard]] Result<TextureRef> getTexture(ResourceKey key) const noexcept;
	/** Schedule one producer output even when no window image references or presents it. */
	[[nodiscard]] Result<ViewportProductionTicket>
	requestProduction(ViewportImageSource source, PixelExtent requestedExtent = {}) noexcept;
	/** Observe admission/completion without scheduling more work or inventing a GPU completion. */
	[[nodiscard]] Result<ViewportProductionSnapshot>
	pollProduction(ViewportProductionTicket ticket) const noexcept;
	/** Cancel a caller's pending interest; accepted execution remains retained through proof. */
	[[nodiscard]] Status cancelProduction(ViewportProductionTicket ticket) noexcept;
	/** Release ticket metadata; this never cancels or releases accepted graphics work. */
	[[nodiscard]] Status releaseProduction(ViewportProductionTicket ticket) noexcept;
#if FLOWUI_VIEWPORT_INTEROP
	/** Borrow the selected native interoperability roots. */
	[[nodiscard]] Result<std::reference_wrapper<const NativeViewportInterop>>
	getVulkanInterop() const noexcept;
#endif
private:
	friend class App;
	friend struct detail::renderer::ViewportManagerAccess;
	[[nodiscard]] Result<bool>
	createInternal(ResourceKey key, const ViewPortCreateInfo& info,
				   const NativeViewportCreateInfo* nativeInfo,
				   detail::renderer::OwnedCommonViewportCallback callback = {}) noexcept;
#if FLOWUI_VIEWPORT_INTEROP
	[[nodiscard]] Result<bool>
	registerNativeProducer(ResourceKey key, const NativeViewportCreateInfo& info,
						   std::unique_ptr<NativeViewportProducer> producer) noexcept;
#endif
	void init(detail::storage::StorageBinding& storage,
			  detail::renderer::ActiveDeviceContext& context, WindowId window,
			  uint32_t framesInFlight, MissingVisualPolicy missingPolicy);
	void onFrameStart(detail::renderer::ActiveDeviceContext& context, uint32_t frameIndex);
#if FLOW_UI_DEV_MODE
	void prepare_dev_captures(const detail::storage::FrameToken& frame) noexcept;
	void mark_dev_captures_submitted(uint64_t serial) noexcept;
	void collect_dev_captures() noexcept;
#endif
	void prepareFrameTargets(Clay_RenderCommandArray& commands, float scaleX, float scaleY);
	void remapRenderCommandsForFrame(Clay_RenderCommandArray& commands, uint32_t frameIndex);
	[[nodiscard]] std::span<const TextureHandle>
	prepareCommonFrame(const detail::storage::FrameToken& frame,
					   const detail::manager_storage::FontFrameView& fonts, ImageManager& images,
					   IconManager* icons);
	void encodeCommonFrame(const detail::storage::FrameToken& frame);
	void commitFrameLayouts(uint64_t frameEpoch) noexcept;
	void cancelFrameLayouts(uint64_t frameEpoch) noexcept;
	[[nodiscard]] bool hasPendingProduction() const noexcept;
	void commitProduction(uint64_t frameEpoch,
						  const detail::storage::SubmissionToken& receipt) noexcept;
	void failProduction(uint64_t frameEpoch, FlowUiError error) noexcept;
#if FLOW_UI_AGENTIC_WORKFLOW
	void set_agentic_frame_context(uint64_t appTick, uint64_t windowFrame) noexcept;
	void mark_agentic_submitted(uint64_t submissionSerial) noexcept;
	void mark_agentic_recorded(ViewportId source, uint32_t frameSlot) noexcept;
#endif
	void recordFramePasses(detail::renderer::ActiveDeviceContext& context,
						   detail::renderer::ActiveCommandBuffer commandBuffer, uint32_t frameIndex
#if FLOW_UI_DEV_MODE
						   ,
						   devSystems::DevTimingRecorder* timingRecorder = nullptr,
						   devSystems::GpuTimingCommandContext* gpuTiming = nullptr
#endif
	);
	void destroyDrained(detail::renderer::ActiveDeviceContext& context);
	void resetFrameTracking();
	[[nodiscard]] bool resizeRequired() const;
	detail::storage::StorageBinding* storage_ = nullptr;
	MissingVisualPolicy missingPolicy_ = MissingVisualPolicy::UseFallbackTexture;
	WindowId windowId_ = InvalidWindowId;
	uint64_t controllerHandle_ = 0;
	detail::renderer::ActiveViewportController* controller_ = nullptr;
#if FLOW_UI_AGENTIC_WORKFLOW
	uint64_t agentic_app_tick_ = 0;
	uint64_t agentic_window_frame_ = 0;
#endif
};
} // namespace FlowUi
