#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererNativeFwd.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorPolicy.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"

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

/** @addtogroup flowui_viewport_manager
 * @{
 */

/**
 * @brief Non-owning identity of one registered common producer.
 *
 * Recreating the same key never revives a handle invalidated by removal or window
 * retirement. Operations check the storage domain, window, generation and payload type.
 */
template <typename Payload> class CommonViewportHandle {
public:
	/**
	 * @brief Return the window-local key by value.
	 * The numeric identity is independent of the optional development spelling, which
	 * borrows retained diagnostic storage and may be empty.
	 */
	[[nodiscard]] ResourceKey key() const noexcept { return key_; }
	/** @brief Identify this generation as a producer dependency. */
	[[nodiscard]] ViewportImageSource imageSource() const noexcept { return source_; }
	/** @brief Test whether a producer identity was assigned. This does not query liveness. */
	[[nodiscard]] explicit operator bool() const noexcept { return bool(source_.producer); }

private:
	friend class ViewPortManager;
	ViewportImageSource source_{};
	ResourceKey key_{};
};

/**
 * @brief Nonthrowing producer that returns a borrowed primitive range.
 *
 * The returned span must survive immediate ingestion after the callback returns.
 * Use ViewportPrimitiveBuffer::finish() or ViewportContext::copyPrimitives() for
 * output assembled in callback-local storage.
 */
template <typename Payload>
using ViewportSpanCallback = Result<std::span<const ViewportPrimitive>> (*)(
	ViewportContext&, const Payload&) noexcept;

/**
 * @brief Settings and callback moved into a typed producer by registerCommon().
 *
 * The callback receives a preparation context and a const payload reference for
 * the duration of the call. It must be nonthrowing and return a Result containing
 * an owned contiguous primitive range or the span described by ViewportSpanCallback.
 * FlowUi consumes the result synchronously. Keep captured references live for the
 * registration. Use std::monostate when no payload is required.
 */
template <typename Payload = std::monostate,
		  typename RenderCallback = ViewportSpanCallback<Payload>>
struct CommonViewportDefinition {
	CommonViewportSettings settings{}; /**< Camera, sizing, dependencies and preparation capacity. */
	/** @brief Unique key for the owning window. Keep input spelling live through registration. */
	ResourceKey key{};
	RenderCallback render{}; /**< Required callable retained by the manager until removal or teardown. */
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

/** @brief Owns one arbitrary payload through CPU ingestion. */
class ViewportPayloadOwner {
public:
	virtual ~ViewportPayloadOwner() noexcept = default;
	[[nodiscard]] virtual const void* data() const noexcept = 0;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Size of the allocation containing this payload. */
	[[nodiscard]] virtual std::size_t devOwnedBytes() const noexcept = 0;
#endif
};

/** @brief Borrowed construction argument. The first accepted supplier alone invokes the factory. */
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
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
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
/** @brief Owns the typed callback and synchronously lowers its result while the result lives. */
class TypedViewportCallbackOwner {
public:
	virtual ~TypedViewportCallbackOwner() noexcept = default;
	[[nodiscard]] virtual Status invoke(ViewportContext&, const void*, ViewportPrimitiveSink) noexcept = 0;
	[[nodiscard]] virtual const std::type_info& payloadType() const noexcept = 0;
	[[nodiscard]] virtual bool requiresPayload() const noexcept = 0;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Size of the allocation containing this typed callback. */
	[[nodiscard]] virtual std::size_t devOwnedBytes() const noexcept = 0;
#endif
};

template <typename Payload, typename Callback>
	requires TypedViewportCallback<Callback, Payload>
class TypedViewportCallbackModel final : public TypedViewportCallbackOwner {
public:
	explicit TypedViewportCallbackModel(Callback&& callback) : callback_(std::move(callback)) {}
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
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

/** @brief Identifies one entry in a particular offscreen production request. */
class ViewportProductionBinding {
private:
	friend class ViewportProductionRequest;
	ViewportImageSource source_{};
	uint64_t requestIdentity_ = 0;
};

/**
 * @brief Build one offscreen request owning its payloads and borrowing its manager.
 *
 * Bind each producer at most once, before planning or preparation. A binding
 * must name a live generation from this manager's storage domain and window.
 * Supply a payload for each typed producer in the dependency graph that needs one.
 * After moving or successfully submitting, the source builder cannot bind or submit.
 */
class ViewportProductionRequest {
public:
	/** @brief Transfer the request, its bindings and payloads to a new builder. */
	ViewportProductionRequest(ViewportProductionRequest&&) noexcept;
	/** @brief Abandon any unsubmitted request and take the source request. */
	ViewportProductionRequest& operator=(ViewportProductionRequest&&) noexcept;
	/** @brief Destroy unsubmitted payloads without scheduling work. */
	~ViewportProductionRequest() noexcept;

	/**
	 * @brief Own a copy or moved value of the producer's exact payload type.
	 *
	 * The request owns the payload object only. Keep any referenced data valid through
	 * consumption or abandonment. Returns a binding usable only with this request.
	 */
	template <typename Payload, typename Source>
		requires std::same_as<Payload, std::remove_cvref_t<Source>> &&
				 std::constructible_from<Payload, Source&&>
	[[nodiscard]] Result<ViewportProductionBinding> bind(CommonViewportHandle<Payload> handle,
														 Source&& payload) noexcept {
		return bindTyped(handle.imageSource(), typeid(Payload),
			detail::renderer::viewportPayloadSource<Payload>(std::forward<Source>(payload)));
	}
	/** @brief Bind a typed producer that explicitly uses std::monostate. */
	[[nodiscard]] Result<ViewportProductionBinding> bind(CommonViewportHandle<std::monostate> handle) noexcept {
		return bindTyped(handle.imageSource(), typeid(std::monostate), {});
	}
	/** @brief Bind a logical producer. A required typed payload makes this overload fail. */
	[[nodiscard]] Result<ViewportProductionBinding> bind(ViewportImageSource source) noexcept;
	/**
	 * @brief Queue the bound root and its dependencies as a single request.
	 *
	 * Use a root binding from this request. Stale generations, cycles, unrelated
	 * bindings and missing payloads fail validation. Extents and ticket capacity
	 * follow ViewPortManager::requestProduction().
	 * @return A ticket for pollProduction() on success. Success consumes the builder
	 * and transfers the inputs to the queue. It does not imply execution.
	 */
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

/** @brief Window-local offscreen producer. Resource identities remain owned by the manager and storage. */
class ViewPort {
public:
	/**
	 * @brief Return the canonical ResourceKey value, or an empty key if detached.
	 * The numeric key owns no text. Its optional diagnostic spelling is a borrowed
	 * view into retained development storage.
	 */
	[[nodiscard]] ResourceKey getKey() const noexcept;
	/** @brief Whether a nonempty output target is available. */
	[[nodiscard]] bool hasValidSize() const noexcept;
	/** @brief Observe the selected output dimensions in framebuffer pixels. */
	[[nodiscard]] PixelExtent getSize() const noexcept;
	/** @brief Borrow the logical output publication for this frame. */
	[[nodiscard]] TextureRef textureRef() const noexcept;
	/** @brief Export the producer identity for a declared viewport dependency. */
	[[nodiscard]] ViewportImageSource imageSource() const noexcept;
	/** @brief Observe effective logical coordinates, output dimensions and camera revision. */
	[[nodiscard]] ViewportMetrics metrics() const noexcept;
	/**
	 * @brief Map a point relative to the image element's top left through fit and camera.
	 * See mapViewportInput() for units, outside classification and mapping errors.
	 */
	[[nodiscard]] Result<ViewportInputPosition>
	mapInput(Point2D position, LogicalExtent2D imageElementExtent, TextureFitMode fit,
			 Point2D uiToPixelScale = {1, 1}) const noexcept;
	/**
	 * @brief Replace the common preparation callback, including move-only captures.
	 * Use only for an untyped common producer outside active planning or preparation.
	 * Keep any borrowed captures alive until replacement, clearing or removal.
	 * The callback must return Status without throwing. Failure preserves the old binding.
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
	/** @brief Stop producing common commands while retaining the output registration. */
	[[nodiscard]] Status clearPrepareCallback() noexcept;
	/** @brief Whether a common preparation callback is installed. */
	[[nodiscard]] bool hasPrepareCallback() const noexcept;
	/** @brief Publish a camera snapshot for subsequent preparation attempts. */
	[[nodiscard]] Status setView(const ViewportView& view) noexcept;
	/** @brief Publish an explicit logical extent, or zero dimensions to follow output pixels. */
	[[nodiscard]] Status setLogicalExtent(LogicalExtent2D extent) noexcept;
	/** @brief Replace common producer dependencies atomically.
	 * Stale, foreign, cyclic and self dependencies are rejected. */
	[[nodiscard]] Status setInputs(ViewportInputSet inputs) noexcept;
	/** @brief Publish the premultiplied-linear clear color. */
	[[nodiscard]] Status setClearColor(float red, float green, float blue, float alpha);
	/** @brief Observe the clear color. */
	[[nodiscard]] std::array<float, 4> clearColor() const noexcept;
	/** @brief Configure clearing of subsequent native passes. Common outputs always clear and replay. */
	[[nodiscard]] Status setClearEveryFrame(bool enabled);
	/** @brief Observe the configured native clear policy. */
	[[nodiscard]] bool clearEveryFrame() const noexcept;

private:
	friend class ViewPortManager;
	[[nodiscard]] Status
	setPrepareCallbackOwned(detail::renderer::OwnedCommonViewportCallback&& callback) noexcept;
	detail::manager_storage::ViewportFacadeState* state_ = nullptr;
};

/**
 * @brief Register, configure and schedule viewport producers for one live window.
 *
 * Check AppService::viewPorts() with the intended WindowId, for example
 * `app.viewPorts(ui.windowId())` during a build. Borrow the returned manager only
 * while that window and its service are live. Register before planning or preparation.
 */
class ViewPortManager {
public:
	/**
	 * @brief Register a typed producer and return a generation-bound handle.
	 *
	 * Registration moves the callable, copies the input edges and retains the canonical
	 * key. A null callback pointer, invalid settings or duplicate key fails registration.
	 * Supply required payloads for each production through the UI or offscreen request.
	 */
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
	/**
	 * @brief Look up a registered common producer by window-local key and payload type.
	 * A missing key fails with ViewportNotFound. A producer or payload type mismatch
	 * fails with ResourceHandleInvalid. Success identifies the current generation.
	 */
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
	/** @brief Update this producer's camera before the frame plan is admitted. */
	template <typename Payload>
	[[nodiscard]] Status setCamera(CommonViewportHandle<Payload> handle, ViewportCamera camera) noexcept {
		return setTypedCamera(handle.imageSource(), typeid(Payload), camera);
	}
	/** @brief Set the premultiplied-linear clear color of a typed producer. */
	template <typename Payload>
	[[nodiscard]] Status setClearColor(CommonViewportHandle<Payload> handle,
									   std::array<float, 4> color) noexcept {
		return setTypedClearColor(handle.imageSource(), typeid(Payload), color);
	}
	/** @brief Replace the declared input edges of a typed producer. */
	template <typename Payload>
	[[nodiscard]] Status setInputs(CommonViewportHandle<Payload> handle, ViewportInputSet inputs) noexcept {
		return setTypedInputs(handle.imageSource(), typeid(Payload), inputs);
	}
	/** @brief Remove this exact producer generation. */
	template <typename Payload>
	[[nodiscard]] Status remove(CommonViewportHandle<Payload> handle) noexcept {
		return removeTyped(handle.imageSource(), typeid(Payload));
	}
	/**
	 * @brief Borrow input routed to this Clay occurrence for the active UI build.
	 * The spans expire with the frame. Events use the last accepted presentation.
	 */
	template <typename Payload>
	[[nodiscard]] Result<ViewportInputSnapshot> input(CommonViewportHandle<Payload> handle,
												   Clay_ElementId occurrence) const noexcept {
		return typedInput(handle.imageSource(), typeid(Payload), occurrence.id);
	}
	/**
	 * @brief Register a common viewport for this window with no preparation callback.
	 *
	 * Each demanded output clears and replays its commands. FollowLargestUiUse
	 * sizes from UI demand by default. FixedPixels selects a configured size.
	 * Offscreen production can request an explicit extent subject to the same policy.
	 * @return True on registration. A duplicate key or invalid configuration is an error.
	 */
	[[nodiscard]] Result<bool> create(ResourceKey key,
									  const ViewPortCreateInfo& createInfo = {}) noexcept;
	/**
	 * @brief Register a common producer with an owned, nonthrowing preparation callback.
	 * The callable returns Status. Keep borrowed captures alive while installed.
	 * Failed registration publishes no producer.
	 */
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

	/**
	 * @brief Remove a producer and retire its output, invalidating borrowed facades.
	 * @return True on removal, false for a valid absent key, or an error on failure.
	 */
	[[nodiscard]] Result<bool> remove(ResourceKey key) noexcept;
	/** @brief Test window-local membership. A valid absent key succeeds with false. */
	[[nodiscard]] Result<bool> contains(ResourceKey key) const noexcept;
	/**
	 * @brief Borrow a mutable facade until producer removal or window retirement.
	 * @return A successful null pointer for a valid absent key. Invalid keys fail.
	 */
	[[nodiscard]] Result<ViewPort*> getViewPort(ResourceKey key) noexcept;
	/**
	 * @brief Borrow a read-only facade until producer removal or window retirement.
	 * @return A successful null pointer for a valid absent key. Invalid keys fail.
	 */
	[[nodiscard]] Result<const ViewPort*> getViewPort(ResourceKey key) const noexcept;
	/**
	 * @brief Resolve the current logical publication.
	 * A valid absent key succeeds with an unavailable TextureRef. The configured
	 * missing-visual policy selects fallback or skipping. Invalid keys fail.
	 */
	[[nodiscard]] Result<TextureRef> getTexture(ResourceKey key) const noexcept;
	/**
	 * @brief Queue production without requiring a window image or presentation.
	 *
	 * Pass a live source from this window with no required payloads in its dependency
	 * graph. Two zero dimensions use the current size. One zero dimension is invalid.
	 * FixedPixels requires the selected fixed size. Oversize requests follow the limit
	 * policy. The manager holds at most 64 outstanding ticket records, including
	 * terminal results. Release observed tickets to recover capacity.
	 * @return A pending ticket on success, or an error such as StorageCapacityExceeded.
	 */
	[[nodiscard]] Result<ViewportProductionTicket>
	requestProduction(ViewportImageSource source, PixelExtent requestedExtent = {}) noexcept;
	/**
	 * @brief Start an offscreen builder before frame planning or preparation.
	 * Keep this manager alive through all bind and submit calls.
	 */
	[[nodiscard]] Result<ViewportProductionRequest> productionRequest() noexcept;
	/**
	 * @brief Queue a typed root with an owned payload under the same extent and ticket limits.
	 *
	 * Use productionRequest() when any dependency also needs a payload.
	 * A successful request still requires polling and ticket release.
	 */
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
	/**
	 * @brief Read the latest ticket state without scheduling work.
	 *
	 * Accepted means submitted. Completed requires the storage completion serial
	 * to cover this submission. Inspect the snapshot for cancellation or failure.
	 * Foreign, invalid and released tickets fail lookup.
	 */
	[[nodiscard]] Result<ViewportProductionSnapshot>
	pollProduction(ViewportProductionTicket ticket) const noexcept;
	/**
	 * @brief Cancel pending work before admission and release its retained inputs.
	 *
	 * Repeating cancellation of a canceled ticket succeeds. Active planning of the
	 * request, preparation and already admitted execution prevent cancellation.
	 * Call releaseProduction() separately to free the record.
	 */
	[[nodiscard]] Status cancelProduction(ViewportProductionTicket ticket) noexcept;
	/**
	 * @brief Erase the record and any retained inputs, invalidating all ticket copies.
	 *
	 * Release can fail during preparation or while a pending request is in the active
	 * plan. Releasing pending, unplanned work removes it from scheduling. Accepted
	 * graphics work remains protected until completion.
	 */
	[[nodiscard]] Status releaseProduction(ViewportProductionTicket ticket) noexcept;
	/** @brief Observe shared viewport limits and availability of the selected provider's native extension. */
	[[nodiscard]] ViewportCapabilities capabilities() const noexcept;
#if FLOWUI_CONFIG_DEV_MODE
	/**
	 * @brief Developer-only view of the current producer and latest completed capture.
	 *
	 * A pending or failed request may coexist with an older completed capture.
	 * An empty capture_texture means no published copy is available. Captured
	 * dimensions, generation, frame and serial then read as zero and the format is
	 * undefined. The visitor borrows this view without scheduling production.
	 */
	struct DevViewportView {
		/** @brief Canonical numeric selector, independent of its display spelling. */
		ResourceKey selector{};
		std::string_view key{}; /**< Borrowed diagnostic spelling, possibly empty. */
		/** @brief Latest completed texture. Use retain_dev_capture() for a longer hold. */
		TextureHandle capture_texture{};
		uint64_t generation = 0; /**< Current output allocation generation. */
		uint64_t captured_frame = 0, /**< Frame of the captured source. */
			captured_generation = 0, /**< Source allocation generation at capture. */
			captured_submission = 0; /**< Serial of the completed capture submission. */
		uint32_t width = 0, /**< Current output width in pixels. */
			height = 0; /**< Current output height in pixels. */
		uint32_t captured_width = 0, /**< Captured width in pixels. */
			captured_height = 0; /**< Captured height in pixels. */
		PixelFormat format{}, /**< Current output format. */
			captured_format{}; /**< Captured texture format. */
		bool has_callback = false, /**< Whether a common or native callback is installed. */
			clear_every_frame = true; /**< Configured clear flag. Native Discard can skip initialization. */
		bool capture_supported = false, /**< Whether this format can be captured. */
			capture_pending = false, /**< A copy is requested or awaiting completion. */
			capture_failed = false; /**< A capture attempt reported failure. */
	};
	/** @brief Return false to stop visiting without scheduling a render. */
	using DevViewportVisitor = bool (*)(void*, const DevViewportView&);
	/** @brief Visit producer and capture metadata. Each view expires on callback return. */
	[[nodiscard]] Result<bool> visitDevViewports(void* target,
												 DevViewportVisitor visitor) const noexcept;
	/** @brief Request a copy on the next natural render. Unsupported providers fail. */
	[[nodiscard]] Status request_dev_capture(ResourceKey key) noexcept;
	/** @brief Release an observation cache while preserving its source producer. */
	void release_dev_capture(ResourceKey key) noexcept;
	/** @brief Retain an exact completed capture publication with its registered storage lifetime. */
	[[nodiscard]] Result<TextureHandle> retain_dev_capture(ResourceKey key,
														   TextureHandle expectedCapture) noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Append borrowed observational memory accounting. */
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
#if FLOWUI_CONFIG_DEV_MODE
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
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	void set_agentic_frame_context(uint64_t appTick, uint64_t windowFrame) noexcept;
	void mark_agentic_submitted(uint64_t submissionSerial) noexcept;
	void mark_agentic_recorded(ViewportId source, uint32_t frameSlot) noexcept;
#endif
	void recordFramePasses(detail::renderer::ActiveDeviceContext& context,
						   detail::renderer::ActiveCommandBuffer commandBuffer, uint32_t frameIndex
#if FLOWUI_CONFIG_DEV_MODE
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
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	uint64_t agentic_app_tick_ = 0;
	uint64_t agentic_window_frame_ = 0;
#endif
};
/** @} */
} // namespace FlowUi
