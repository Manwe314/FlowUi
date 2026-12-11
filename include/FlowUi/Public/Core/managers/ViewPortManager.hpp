#pragma once

#include "FlowUi/Private/Core/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/providerSelection/renderer/RendererNativeFwd.hpp"
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Core/errorManagement/ErrorPolicy.hpp"
#include "FlowUi/Public/Core/identificationTypes/WindowId.hpp"

#include <array>
#include <clay.h>
#include <cstdint>
#include <functional>
#include <memory>
#include <ranges>
#include <string_view>
#include <typeinfo>
#include <utility>
#include <vector>

namespace FlowUi {
namespace detail {
class AppRuntime;
}
class UiManager;
class ViewPortManager;
class ViewportProductionRequest;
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
struct ViewportRecord;
struct ViewportProductionInput;
struct FontFrameView;
} // namespace detail::manager_storage
namespace detail::renderer {
class NativeViewportBinding;
struct ViewportOutputConfiguration;
struct ViewportManagerAccess;
}
namespace detail::text { class TextLayoutService; }
namespace devSystems {
class DevTimingRecorder;
class MemorySampleSink;
struct GpuTimingCommandContext;
} // namespace devSystems

/** Typed identity of one registered common producer. */
template <typename Payload> class CommonViewportHandle {
public:
	/** Observe the window-local resource key. */
	[[nodiscard]] ResourceKey key() const noexcept { return key_; }
	/** Identify this generation as a producer dependency. */
	[[nodiscard]] ViewportImageSource imageSource() const noexcept { return source_; }
	/** Test whether this value was initialized by registration. */
	[[nodiscard]] explicit operator bool() const noexcept { return bool(source_.producer); }

private:
	friend class ViewPortManager;
	ViewportImageSource source_{};
	ResourceKey key_{};
};

/** Callback signature for producers that borrow their output. */
template <typename Payload>
using ViewportSpanCallback = Result<std::span<const ViewportPrimitive>> (*)(
	ViewportContext&, const Payload&) noexcept;

/** Settings and implementation for a registered typed producer. */
template <typename Payload = std::monostate,
		  typename RenderCallback = ViewportSpanCallback<Payload>>
struct CommonViewportDefinition {
	CommonViewportSettings settings{};
	ResourceKey key{};
	RenderCallback render{};
};

namespace detail::renderer {
template <typename Output>
concept ViewportContiguousOutput =
	std::ranges::contiguous_range<const Output> && std::ranges::sized_range<const Output> &&
	std::same_as<std::ranges::range_value_t<const Output>, ViewportPrimitive> &&
	std::is_nothrow_destructible_v<Output> &&
	(!std::ranges::borrowed_range<Output> ||
	 std::same_as<Output, std::span<const ViewportPrimitive>>) &&
	requires(const Output& output) {
		{ std::ranges::data(output) } noexcept -> std::convertible_to<const ViewportPrimitive*>;
		{ std::ranges::size(output) } noexcept -> std::convertible_to<std::size_t>;
	};

template <typename Return> inline constexpr bool isTypedViewportReturn = false;
template <ViewportContiguousOutput Output>
inline constexpr bool isTypedViewportReturn<Result<Output>> = true;

template <typename Callback, typename Payload>
concept TypedViewportCallback = std::is_nothrow_destructible_v<Payload> &&
	std::same_as<Payload, std::remove_cvref_t<Payload>> && std::constructible_from<Callback, Callback&&> &&
	requires(Callback& callback, ViewportContext& context, const Payload& payload) {
		requires isTypedViewportReturn<decltype(std::invoke(callback, context, payload))>;
		{ std::invoke(callback, context, payload) } noexcept;
	};

/** Owns one arbitrary payload through CPU ingestion. */
class ViewportPayloadOwner {
public:
	virtual ~ViewportPayloadOwner() noexcept = default;
	[[nodiscard]] virtual const void* data() const noexcept = 0;
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	/** Size of the allocation containing this payload. */
	[[nodiscard]] virtual std::size_t devOwnedBytes() const noexcept = 0;
#endif
};

/** Borrowed construction argument. The first accepted supplier alone invokes the factory. */
struct ViewportPayloadSource {
	const void* input = nullptr;
	std::unique_ptr<ViewportPayloadOwner> (*make)(const void*) = nullptr;
};

template <typename Payload, typename Source>
	requires std::constructible_from<Payload, Source&&> &&
			 std::is_nothrow_destructible_v<Payload>
[[nodiscard]] ViewportPayloadSource viewportPayloadSource(Source&& source) noexcept {
	struct Owner final : ViewportPayloadOwner {
		explicit Owner(Source&& input) : value(std::forward<Source>(input)) {}
		[[nodiscard]] const void* data() const noexcept override { return std::addressof(value); }
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
		[[nodiscard]] std::size_t devOwnedBytes() const noexcept override { return sizeof(Owner); }
#endif
		Payload value;
	};
	return {std::addressof(source), [](const void* input) -> std::unique_ptr<ViewportPayloadOwner> {
		using Input = std::remove_reference_t<Source>;
		auto& value = *const_cast<Input*>(static_cast<const Input*>(input));
		return std::make_unique<Owner>(std::forward<Source>(value));
	}};
}
/** Owns the typed callback and synchronously lowers its result while the result lives. */
class TypedViewportCallbackOwner {
public:
	virtual ~TypedViewportCallbackOwner() noexcept = default;
	[[nodiscard]] virtual Status invoke(ViewportContext&, const void*, ViewportPrimitiveSink) noexcept = 0;
	[[nodiscard]] virtual const std::type_info& payloadType() const noexcept = 0;
	[[nodiscard]] virtual bool requiresPayload() const noexcept = 0;
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	/** Size of the allocation containing this typed callback. */
	[[nodiscard]] virtual std::size_t devOwnedBytes() const noexcept = 0;
#endif
};

template <typename Payload, typename Callback>
	requires TypedViewportCallback<Callback, Payload>
class TypedViewportCallbackModel final : public TypedViewportCallbackOwner {
public:
	explicit TypedViewportCallbackModel(Callback&& callback) : callback_(std::move(callback)) {}
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	[[nodiscard]] std::size_t devOwnedBytes() const noexcept override {
		return sizeof(TypedViewportCallbackModel);
	}
#endif
	[[nodiscard]] Status invoke(ViewportContext& context, const void* payload,
								ViewportPrimitiveSink sink) noexcept override {
		if constexpr (std::same_as<Payload, std::monostate>) {
			const std::monostate noPayload{};
			return invokeTyped(context, noPayload, sink);
		} else {
			if (!payload)
				return unexpectedError(makeError(ErrorCode::ViewportPayloadMissing,
												 ErrorSite::ViewportPrepare));
			return invokeTyped(context, *static_cast<const Payload*>(payload), sink);
		}
	}
	[[nodiscard]] const std::type_info& payloadType() const noexcept override {
		return typeid(Payload);
	}
	[[nodiscard]] bool requiresPayload() const noexcept override { return !std::same_as<Payload, std::monostate>; }

private:
	[[nodiscard]] Status invokeTyped(ViewportContext& context, const Payload& payload,
									 ViewportPrimitiveSink sink) noexcept {
		const auto result = std::invoke(callback_, context, payload);
		if (!result)
			return unexpectedError(result.error());
		return sink(std::span<const ViewportPrimitive>{std::ranges::data(*result),
													 std::ranges::size(*result)});
	}
	Callback callback_;
};
} // namespace detail::renderer

/** Identifies one entry in a particular offscreen production request. */
class ViewportProductionBinding {
private:
	friend class ViewportProductionRequest;
	ViewportImageSource source_{};
	uint64_t requestIdentity_ = 0;
};

/** Move-only builder that owns payloads for a single offscreen dependency closure. */
class ViewportProductionRequest {
public:
	ViewportProductionRequest(ViewportProductionRequest&&) noexcept;
	ViewportProductionRequest& operator=(ViewportProductionRequest&&) noexcept;
	~ViewportProductionRequest() noexcept;

	/** Own a typed payload for this request. A second binding to the same producer is rejected. */
	template <typename Payload, typename Source>
		requires std::same_as<Payload, std::remove_cvref_t<Source>> &&
				 std::constructible_from<Payload, Source&&>
	[[nodiscard]] Result<ViewportProductionBinding> bind(CommonViewportHandle<Payload> handle,
														 Source&& payload) noexcept {
		return bindTyped(handle.imageSource(), typeid(Payload),
			detail::renderer::viewportPayloadSource<Payload>(std::forward<Source>(payload)));
	}
	/** Select a producer that does not require a payload. */
	[[nodiscard]] Result<ViewportProductionBinding> bind(CommonViewportHandle<std::monostate> handle) noexcept {
		return bindTyped(handle.imageSource(), typeid(std::monostate), {});
	}
	/** Select a logical producer that does not require a typed payload. */
	[[nodiscard]] Result<ViewportProductionBinding> bind(ViewportImageSource source) noexcept;
	/** Queue the supplied root and complete closure. A successful submission consumes this builder. */
	[[nodiscard]] Result<ViewportProductionTicket> submit(ViewportProductionBinding root,
																 PixelExtent requestedExtent = {}) noexcept;

private:
	friend class ViewPortManager;
	struct State;
	explicit ViewportProductionRequest(std::unique_ptr<State> state) noexcept;
	[[nodiscard]] Result<ViewportProductionBinding> bindTyped(ViewportImageSource source,
		const std::type_info& payloadType, detail::renderer::ViewportPayloadSource payload) noexcept;
	[[nodiscard]] Result<ViewportProductionBinding> bindSource(ViewportImageSource source,
		const std::type_info* payloadType, detail::renderer::ViewportPayloadSource payload) noexcept;
	std::unique_ptr<State> state_;
};

/** Window-local offscreen producer. Resource identities remain owned by the manager and storage. */
class ViewPort {
public:
	/** Borrow the registration key until removal. */
	[[nodiscard]] ResourceKey getKey() const noexcept;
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
	/** Own a typed common producer and return its generation-bound handle. */
	template <typename Payload, typename Callback>
		requires detail::renderer::TypedViewportCallback<Callback, Payload>
	[[nodiscard]] Result<CommonViewportHandle<Payload>>
	registerCommon(CommonViewportDefinition<Payload, Callback>&& definition) noexcept try {
		if constexpr (std::is_pointer_v<Callback>) {
			if (!definition.render)
				return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid,
												 ErrorSite::ViewportCreate));
		}
		auto callback = std::make_unique<detail::renderer::TypedViewportCallbackModel<Payload, Callback>>(
			std::move(definition.render));
		const auto source = registerTyped(definition.key, definition.settings, std::move(callback));
		if (!source)
			return unexpectedError(source.error());
		CommonViewportHandle<Payload> handle{};
		handle.source_ = *source;
		handle.key_ = definition.key;
		return handle;
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportCreate));
	}
	/** Look up a registered common producer by window-local key and payload type. */
	template <typename Payload>
	[[nodiscard]] Result<CommonViewportHandle<Payload>> getCommon(ResourceKey key) const noexcept {
		const auto facade = getViewPort(key);
		if (!facade)
			return unexpectedError(facade.error());
		if (!*facade)
			return unexpectedError(makeError(ErrorCode::ViewportNotFound, ErrorSite::ViewportLookup));
		const auto source = (*facade)->imageSource();
		const auto record = findTyped(source, typeid(Payload), ErrorSite::ViewportLookup);
		if (!record)
			return unexpectedError(record.error());
		CommonViewportHandle<Payload> handle{};
		handle.source_ = source;
		handle.key_ = (*facade)->getKey();
		return handle;
	}
	/** Update this producer's camera before the frame plan is admitted. */
	template <typename Payload>
	[[nodiscard]] Status setCamera(CommonViewportHandle<Payload> handle, ViewportCamera camera) noexcept {
		return setTypedCamera(handle.imageSource(), typeid(Payload), camera);
	}
	/** Set the premultiplied-linear clear color of a typed producer. */
	template <typename Payload>
	[[nodiscard]] Status setClearColor(CommonViewportHandle<Payload> handle,
									   std::array<float, 4> color) noexcept {
		return setTypedClearColor(handle.imageSource(), typeid(Payload), color);
	}
	/** Replace the declared input edges of a typed producer. */
	template <typename Payload>
	[[nodiscard]] Status setInputs(CommonViewportHandle<Payload> handle, ViewportInputSet inputs) noexcept {
		return setTypedInputs(handle.imageSource(), typeid(Payload), inputs);
	}
	/** Remove this exact producer generation. */
	template <typename Payload>
	[[nodiscard]] Status remove(CommonViewportHandle<Payload> handle) noexcept {
		return removeTyped(handle.imageSource(), typeid(Payload));
	}
	/** Observe the events routed to a presented occurrence during this UI build. */
	template <typename Payload>
	[[nodiscard]] Result<ViewportInputSnapshot> input(CommonViewportHandle<Payload> handle,
												   Clay_ElementId occurrence) const noexcept {
		return typedInput(handle.imageSource(), typeid(Payload), occurrence.id);
	}
	/** Create a common viewport using FollowLargestUiUse, EveryReferencedFrame and ClearAndReplay.
	 */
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

	/** Remove a producer and retire its registered output resources. */
	[[nodiscard]] Result<bool> remove(ResourceKey key) noexcept;
	/** Check a window-local registration. */
	[[nodiscard]] Result<bool> contains(ResourceKey key) const noexcept;
	/** Borrow a facade until removal; absent registrations produce a null pointer. */
	[[nodiscard]] Result<ViewPort*> getViewPort(ResourceKey key) noexcept;
	[[nodiscard]] Result<const ViewPort*> getViewPort(ResourceKey key) const noexcept;
	/** Resolve this producer's logical publication for the current frame. */
	[[nodiscard]] Result<TextureRef> getTexture(ResourceKey key) const noexcept;
	/** Schedule one producer output even when no window image references or presents it. */
	[[nodiscard]] Result<ViewportProductionTicket>
	requestProduction(ViewportImageSource source, PixelExtent requestedExtent = {}) noexcept;
	/** Start an owning offscreen request builder. Its manager must remain live while it is used. */
	[[nodiscard]] Result<ViewportProductionRequest> productionRequest() noexcept;
	/** Queue a typed offscreen producer whose dependencies do not require other payloads. */
	template <typename Payload, typename Source>
		requires std::same_as<Payload, std::remove_cvref_t<Source>> &&
				 std::constructible_from<Payload, Source&&>
	[[nodiscard]] Result<ViewportProductionTicket> requestProduction(CommonViewportHandle<Payload> handle,
																		 Source&& payload, PixelExtent extent = {}) noexcept {
		auto request = productionRequest();
		if (!request)
			return unexpectedError(request.error());
		const auto root = request->bind(handle, std::forward<Source>(payload));
		if (!root)
			return unexpectedError(root.error());
		return request->submit(*root, extent);
	}
	/** Observe admission/completion without scheduling more work or inventing a GPU completion. */
	[[nodiscard]] Result<ViewportProductionSnapshot>
	pollProduction(ViewportProductionTicket ticket) const noexcept;
	/** Cancel a caller's pending interest; accepted execution remains retained through proof. */
	[[nodiscard]] Status cancelProduction(ViewportProductionTicket ticket) noexcept;
	/** Release ticket metadata; this never cancels or releases accepted graphics work. */
	[[nodiscard]] Status releaseProduction(ViewportProductionTicket ticket) noexcept;
	/** Observe shared viewport limits and availability of the selected provider's native extension. */
	[[nodiscard]] ViewportCapabilities capabilities() const noexcept;
#if FLOW_UI_DEV_MODE
	/** Borrowed producer/capture observations; reading does not schedule production. */
	struct DevViewportView {
		/** Canonical numeric selector, independent of its display spelling. */
		ResourceKey selector{};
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
	[[nodiscard]] Status request_dev_capture(ResourceKey key) noexcept;
	/** Release an observation cache while preserving its source producer. */
	void release_dev_capture(ResourceKey key) noexcept;
	/** Retain an exact completed capture publication with its registered storage lifetime. */
	[[nodiscard]] Result<TextureHandle> retain_dev_capture(ResourceKey key,
														   TextureHandle expectedCapture) noexcept;
#endif
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	/** Append borrowed observational memory accounting. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
#endif
private:
	friend class detail::AppRuntime;
	friend class UiManager;
	friend class ViewportProductionRequest;
	friend struct detail::renderer::ViewportManagerAccess;
	[[nodiscard]] Result<ViewportImageSource> registerTyped(
		ResourceKey& key, const CommonViewportSettings& settings,
		std::unique_ptr<detail::renderer::TypedViewportCallbackOwner> callback) noexcept;
	[[nodiscard]] Result<detail::manager_storage::ViewportRecord*> findTyped(
		ViewportImageSource source, const std::type_info& payloadType, ErrorSite site) const noexcept;
	[[nodiscard]] Status setTypedCamera(ViewportImageSource source, const std::type_info& payloadType,
									   ViewportCamera camera) noexcept;
	[[nodiscard]] Status setTypedClearColor(ViewportImageSource source, const std::type_info& payloadType,
										   const std::array<float, 4>& color) noexcept;
	[[nodiscard]] Status setTypedInputs(ViewportImageSource source, const std::type_info& payloadType,
									   ViewportInputSet inputs) noexcept;
	[[nodiscard]] Status removeTyped(ViewportImageSource source, const std::type_info& payloadType) noexcept;
	[[nodiscard]] Result<ViewportInputSnapshot> typedInput(ViewportImageSource source,
		const std::type_info& payloadType, uint32_t occurrence) const noexcept;
	[[nodiscard]] Result<TextureRef> typedTexture(ViewportImageSource source,
												  const std::type_info& payloadType) const noexcept;
	[[nodiscard]] Status declareTyped(ViewportImageSource source, const std::type_info& payloadType,
									  detail::renderer::ViewportPayloadSource payload, TextureRef* texture,
									  uint32_t occurrence, ViewportPresentation presentation) noexcept;
	void beginFrameDeclarations(uint64_t epoch) noexcept;
	void sealFrameDeclarations() noexcept;
	void clearFrameDeclarations() noexcept;
	[[nodiscard]] Result<ViewportProductionTicket> queueProduction(
		ViewportImageSource source, PixelExtent extent,
		std::vector<detail::manager_storage::ViewportProductionInput>&& inputs, bool isolated) noexcept;
	[[nodiscard]] bool selectOffscreenProduction() noexcept;
	void finishOffscreenProduction() noexcept;
	[[nodiscard]] Result<bool>
	createInternal(ResourceKey key, const ViewPortCreateInfo& info,
				   const detail::renderer::ViewportOutputConfiguration* nativeOutput,
				   detail::renderer::OwnedCommonViewportCallback callback = {},
				   std::unique_ptr<detail::renderer::TypedViewportCallbackOwner> typedCallback = {},
				   const CommonViewportSettings* typedSettings = nullptr,
				   detail::renderer::NativeViewportBinding* nativeBinding = nullptr) noexcept;
	void init(detail::storage::StorageBinding& storage,
			  detail::renderer::ActiveDeviceContext& context, WindowId window,
			  uint32_t framesInFlight, MissingVisualPolicy missingPolicy);
	void onFrameStart(detail::renderer::ActiveDeviceContext& context, uint32_t frameIndex);
#if FLOW_UI_DEV_MODE
	void prepare_dev_captures(const detail::storage::FrameToken& frame) noexcept;
	void mark_dev_captures_submitted(uint64_t serial) noexcept;
	void collect_dev_captures() noexcept;
#endif
	void prepareFrameTargets(Clay_RenderCommandArray& commands, float scaleX, float scaleY,
		LogicalExtent2D hostExtent, uint64_t offscreenEpoch);
	void remapRenderCommandsForFrame(Clay_RenderCommandArray& commands, uint32_t frameIndex);
	[[nodiscard]] std::span<const TextureHandle>
	prepareCommonFrame(const detail::storage::FrameToken& frame,
					   const detail::manager_storage::FontFrameView& fonts, ImageManager& images,
					   IconManager* icons, detail::text::TextLayoutService* textLayout);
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
