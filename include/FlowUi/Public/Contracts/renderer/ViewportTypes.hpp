#pragma once

#include "FlowUi/Public/Contracts/input/InputEvents.hpp"
#include "FlowUi/Public/Contracts/renderer/GraphicsTypes.hpp"
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/errorManagement/ErrorSites.hpp"
#include "FlowUi/Public/Core/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/identificationTypes/ViewportId.hpp"
#include "FlowUi/Public/Core/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/managers/types/FontTypes.hpp"

#include <array>
#include <concepts>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string_view>
#include <span>
#include <type_traits>
#include <utility>
#include <variant>

namespace FlowUi {
namespace detail::renderer {
struct CommonViewportAccess;
class CommonViewportCompiler;
} // namespace detail::renderer

/** Fractional rectangle in the viewport's logical coordinate system. */
struct ViewportRect {
	float x = 0;
	float y = 0;
	float width = 0;
	float height = 0;
};
/** Coordinate mapping applied before output scaling. Rendering supports finite nonnegative
 * axis-aligned scales and translations; rotation, shear and reflection are rejected. */
struct ViewportTransform {
	float xx = 1;
	float xy = 0;
	float yx = 0;
	float yy = 1;
	float tx = 0;
	float ty = 0;
};
/** Immutable camera settings captured for one preparation attempt. */
struct ViewportView {
	ViewportTransform worldToLogical{};
};
/** Output and coordinate-system snapshot; the pixel extent already includes output scaling. */
struct ViewportMetrics {
	ViewportView view{};
	LogicalExtent2D logicalExtent{};
	PixelExtent pixelExtent{};
	uint64_t targetGeneration = 0;
	uint64_t revision = 0;
};
/** Persistent producer reference. Removal/recreation never retargets an old identity. */
struct ViewportImageSource {
	WindowId window = InvalidWindowId;
	ViewportId producer{};
	uint64_t storageDomainIdentity = 0;
};
/** Nonreused, window/domain-bound identity for an explicitly scheduled production request. */
struct ViewportProductionTicket {
	uint64_t value = 0;
	uint64_t storageDomainIdentity = 0;
	WindowId window = InvalidWindowId;
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return value != 0 && storageDomainIdentity != 0 && window != InvalidWindowId;
	}
	[[nodiscard]] constexpr bool
	operator==(const ViewportProductionTicket&) const noexcept = default;
};
enum class ViewportProductionState : uint8_t { Pending, Accepted, Completed, Canceled, Failed };
/** Exact execution observation; a production ticket is distinct from an immutable output capture.
 */
struct ViewportProductionSnapshot {
	ViewportImageSource source{};
	FlowUiError error{};
	PixelExtent extent{};
	uint64_t targetGeneration = 0;
	uint64_t contentRevision = 0;
	uint64_t submissionSerial = 0;
	uint64_t frameEpoch = 0;
	ViewportProductionState state = ViewportProductionState::Pending;
};
/** Producer edges copied during registration and validated before preparation callbacks run. */
struct ViewportInputSet {
	std::span<const ViewportImageSource> viewports{};
};
/** Resolution selection independent of the viewport's logical coordinate system. */
enum class ViewportSizingPolicy : uint8_t { FollowLargestUiUse, FixedPixels };
/** Handling of output requests exceeding the selected device's dimensions. */
enum class ViewportLimitPolicy : uint8_t { Reject, ClampToCapabilities };

/** Shared UI settings for an output produced through a renderer's native extension. */
struct NativeViewportUiSettings {
	ViewportInputSet inputs{};
	PixelExtent pixelExtent{};
	uint32_t resizeHysteresisPixels = 4;
	ViewportSizingPolicy sizingPolicy = ViewportSizingPolicy::FollowLargestUiUse;
	ViewportLimitPolicy limitPolicy = ViewportLimitPolicy::Reject;
};

/** SDK-independent viewport capability of the selected window renderer. */
struct ViewportCapabilities {
	PixelExtent maximumExtent{};
	bool nativeViewports = false;
};
/** Sampled color reconstruction required by the common material profile. */
enum class ViewportSampling : uint8_t { LinearClamp, NearestClamp };
/** Bounded candidate arenas, allocated before callback entry and reused by subsequent attempts. */
struct ViewportPreparationLimits {
	uint32_t maximumPrimitives = 16384;
	uint32_t maximumResources = 2048;
};
/** Native-independent common viewport configuration. */
struct ViewPortCreateInfo {
	std::array<float, 4> clearColor{0, 0, 0, 0};
	ViewportView view{};
	LogicalExtent2D logicalExtent{};
	ViewportInputSet inputs{};
	PixelExtent pixelExtent{};
	ViewportPreparationLimits preparationLimits{};
	ViewportSizingPolicy sizingPolicy = ViewportSizingPolicy::FollowLargestUiUse;
	ViewportLimitPolicy limitPolicy = ViewportLimitPolicy::Reject;
	uint32_t resizeHysteresisPixels = 4;
	bool clearEveryFrame = true;
};

/** Direction of the world vertical axis. Surface pixels always increase downwards. */
enum class ViewportWorldYAxis : uint8_t { Down, Up };
/** Resolve each extent independently, or expand two fixed extents to preserve aspect. */
enum class ViewportCameraAspect : uint8_t { Stretch, Expand };

/** Camera centered on a world position. Each zero extent uses the selected surface dimension. */
struct ViewportCamera {
	Point2D center{};
	LogicalExtent2D viewExtent{};
	float zoom = 1;
	ViewportCameraAspect aspect = ViewportCameraAspect::Stretch;
};

/** Resolved camera shared by rendering and input for one selected surface. */
struct ViewportCameraSnapshot {
	double scaleX = 1;
	double scaleY = 1;
	uint64_t configurationRevision = 0;
	ViewportCamera requested{};
	ViewportRect visibleBounds{};
	PixelExtent pixelExtent{};
	ViewportWorldYAxis worldYAxis = ViewportWorldYAxis::Down;

	/** Project a finite world point into fractional surface pixels. */
	[[nodiscard]] Result<Point2D> worldToSurface(Point2D point) const noexcept;
	/** Project both endpoints and normalize to an upright surface rectangle. */
	[[nodiscard]] Result<ViewportRect> worldToSurface(ViewportRect bounds) const noexcept;
	/** Invert the projection, including the configured world Y direction. */
	[[nodiscard]] Result<Point2D> surfaceToWorld(Point2D point) const noexcept;
};

/** Settings for a typed common producer. Clear color is linear premultiplied RGBA. */
struct CommonViewportSettings {
	ViewportCamera camera{};
	std::array<float, 4> clearColor{0, 0, 0, 0};
	ViewportInputSet inputs{};
	PixelExtent fixedPixelExtent{};
	ViewportPreparationLimits preparationLimits{};
	ViewportSizingPolicy sizingPolicy = ViewportSizingPolicy::FollowLargestUiUse;
	ViewportLimitPolicy limitPolicy = ViewportLimitPolicy::Reject;
	uint32_t resizeHysteresisPixels = 4;
	ViewportWorldYAxis worldYAxis = ViewportWorldYAxis::Down;
	bool enableTextLayout = true;
};

/** Placement and pointer behavior for one occurrence of the output in Clay. */
struct ViewportPresentation {
	TextureFitMode fit = TextureFitMode::Contain;
	bool capturePointerOnPress = true;
};

/** Attempt-scoped sampled publication. Retain logical keys between frames, not this token. */
class ViewportImageUse {
public:
	ViewportImageUse() noexcept = default;
	/** Observe the resolved publication without changing its preparation authority. */
	[[nodiscard]] const TextureRef& texture() const noexcept { return texture_; }
	[[nodiscard]] explicit operator bool() const noexcept {
		return attempt_ != 0 && static_cast<bool>(texture_.handle);
	}

private:
	friend struct detail::renderer::CommonViewportAccess;
	friend class detail::renderer::CommonViewportCompiler;
	ViewportImageUse(TextureRef texture, uint64_t attempt) noexcept
		: texture_(texture), attempt_(attempt) {}
	TextureRef texture_{};
	uint64_t attempt_ = 0;
};
/** Caller-positioned glyph in viewport coordinates. No shaping is performed during rendering. */
struct PositionedGlyph {
	ManagedGlyphReference glyph{};
	ViewportRect bounds{};
};
/** Borrowed placement input, copied into the candidate frame when drawn. */
struct PositionedGlyphRun {
	std::span<const PositionedGlyph> glyphs{};
	uint32_t colorRgba8 = 0xffffffffu;
};
/** Attempt-scoped retained font atlas publication. */
class ViewportFontUse {
public:
	ViewportFontUse() noexcept = default;
	[[nodiscard]] uint64_t metricsRevision() const noexcept { return metricsRevision_; }
	[[nodiscard]] FontId face() const noexcept { return face_; }
	[[nodiscard]] explicit operator bool() const noexcept { return attempt_ != 0; }

private:
	friend struct detail::renderer::CommonViewportAccess;
	ViewportFontUse(uint64_t attempt, uint64_t revision, FontId face) noexcept
		: attempt_(attempt), metricsRevision_(revision), face_(face) {}
	uint64_t attempt_ = 0;
	uint64_t metricsRevision_ = 0;
	FontId face_ = 0;
};
/** Attempt-scoped positioned glyph input. */
class ViewportGlyphUse {
public:
	ViewportGlyphUse() noexcept = default;
	/** Placements remain borrowed until draw snapshots their current contents. */
	[[nodiscard]] const PositionedGlyphRun& run() const noexcept { return run_; }
	[[nodiscard]] explicit operator bool() const noexcept { return attempt_ != 0; }

private:
	friend struct detail::renderer::CommonViewportAccess;
	friend class detail::renderer::CommonViewportCompiler;
	ViewportGlyphUse(PositionedGlyphRun run, uint64_t attempt) noexcept
		: run_(run), attempt_(attempt) {}
	PositionedGlyphRun run_{};
	uint64_t attempt_ = 0;
};

/** Singular sampled glyph with authority scoped to the current compilation attempt. */
class ViewportGlyphSample {
public:
	ViewportGlyphSample() noexcept = default;
	[[nodiscard]] explicit operator bool() const noexcept { return attempt_ != 0; }

private:
	friend class detail::renderer::CommonViewportCompiler;
	std::array<float, 4> uv_{};
	uint64_t attempt_ = 0;
	uint32_t atlasLayer_ = 0;
	float distanceRange_ = 0;
};

/** World coordinates are camera mapped. Surface pixels bypass the camera. */
enum class ViewportSpace : uint8_t { World, SurfacePixels };

/** A rectangle with an optional clip in surface pixels. */
struct ViewportPlacement {
	ViewportRect bounds{};
	std::optional<ViewportRect> surfaceClip{};
	ViewportSpace space = ViewportSpace::World;
};

/** Corner radii in visual surface order, measured in the primitive's space. */
struct ViewportCorners {
	float topLeft = 0;
	float topRight = 0;
	float bottomRight = 0;
	float bottomLeft = 0;
};

/** Inside border widths on the visual surface sides, measured in the primitive's space. */
struct ViewportEdges {
	float left = 0;
	float top = 0;
	float right = 0;
	float bottom = 0;
};

/** Rounded fill followed by its optional inside border. Colors are straight sRGB RGBA. */
struct ViewportSolid {
	ViewportPlacement placement{};
	ViewportCorners cornerRadii{};
	ViewportEdges borderWidths{};
	uint32_t fillRgba8 = 0xffffffffu;
	uint32_t borderRgba8 = 0;
};

/** Managed image fitted within a destination and optionally masked by its rounded corners. */
struct ViewportTexturedSolid {
	ViewportImageUse image{};
	ViewportPlacement placement{};
	ViewportCorners cornerRadii{};
	uint32_t tintRgba8 = 0xffffffffu;
	ViewportSampling sampling = ViewportSampling::LinearClamp;
	TextureFitMode fit = TextureFitMode::Stretch;
};

/** One already positioned glyph with upright sampling in either world orientation. */
struct ViewportGlyph {
	ViewportPlacement placement{};
	ViewportGlyphSample glyph{};
	uint32_t colorRgba8 = 0xffffffffu;
};

/** Flat value emitted into an ordered, contiguous common viewport output. */
using ViewportPrimitive = std::variant<ViewportSolid, ViewportTexturedSolid, ViewportGlyph>;

/** Return the positive-area intersection of two finite rectangles in one space. */
[[nodiscard]] ViewportRect intersection(ViewportRect first, ViewportRect second) noexcept;
/** Check overlap in one space. Touching edges have no area. */
[[nodiscard]] bool intersects(ViewportRect first, ViewportRect second) noexcept;

/** Rounded rectangle or border; packed colors are authored straight sRGB RGBA.
 * Nonzero corner radii require uniform output scaling. */
struct ViewportRectangle {
	ViewportRect bounds{};
	std::array<float, 4> cornerRadii{};
	std::array<float, 4> borderWidths{};
	uint32_t colorRgba8 = 0xffffffffu;
	bool border = false;
};
/** Image placement using a resource declaration from this preparation attempt. */
struct ViewportImage {
	ViewportImageUse image{};
	ViewportRect bounds{};
	uint32_t tintRgba8 = 0xffffffffu;
	ViewportSampling sampling = ViewportSampling::LinearClamp;
};
/** Pushes a local transform, composed with the frozen camera. */
struct ViewportPushTransform {
	ViewportTransform transform{};
};
/** Pops the most recently pushed local transform. */
struct ViewportPopTransform {};
/** Pushes a rectangular clip in the current axis-aligned coordinate mapping. */
struct ViewportPushClip {
	ViewportRect bounds{};
};
/** Pops the most recently pushed clip. */
struct ViewportPopClip {};
/** Ordered common vocabulary. */
using ViewportCommand =
	std::variant<ViewportRectangle, ViewportImage, ViewportGlyphUse, ViewportPushTransform,
				 ViewportPopTransform, ViewportPushClip, ViewportPopClip>;

/** One occurrence of a producer's image in the current Clay layout. */
struct ViewportImageOccurrence {
	ViewportRect bounds{};
	ViewportRect clip{};
	Point2D uiToPixelScale{1, 1};
	uint32_t occurrence = 0;
	TextureFitMode fit = TextureFitMode::Contain;
	bool captureOnPress = true;
};

/** Pointer identity is independent of the UI element and producer. */
struct ViewportPointerIdentity {
	InputDeviceId device = 0;
	InputSourceId source = 0;
	InputContactId contact = 0;
	PointerKind kind = PointerKind::Mouse;
	[[nodiscard]] constexpr bool operator==(const ViewportPointerIdentity&) const noexcept = default;
};

/** Mapping from a particular presented or candidate viewport occurrence. */
struct ViewportMappedPosition {
	Point2D surface{};
	Point2D world{};
	uint64_t configurationRevision = 0;
	uint64_t contentRevision = 0;
	/** True only in the fitted image, effective clip, and source window. */
	bool inside = false;
};

/** Current pointer state mapped through both available presentation snapshots. */
struct ViewportPointerState {
	/** Mapping of the current pointer through the previous accepted image, if available. */
	std::optional<ViewportMappedPosition> presentedPosition{};
	/** Mapping through the candidate image; supplied only during preparation. */
	std::optional<ViewportMappedPosition> candidatePosition{};
	ViewportPointerIdentity pointer{};
	ViewportId producer{};
	uint32_t occurrence = 0;
	/** Held buttons, using the ordinal of PointerButton as the bit index. */
	uint8_t buttons = 0;
	bool captured = false;
	bool routedToOccurrence = false;
};

enum class ViewportPointerEventKind : uint8_t { Move, Press, Release, Scroll, Cancel };

/** An ordered input observation mapped against the last accepted presentation. */
struct ViewportPointerEvent {
	std::optional<ViewportMappedPosition> presentedPosition{};
	ViewportPointerIdentity pointer{};
	Point2D position{};
	Point2D scroll{};
	/** Monotonic order within the owning window's viewport input stream. */
	uint64_t sequence = 0;
	ViewportId producer{};
	uint32_t occurrence = 0;
	ViewportPointerEventKind kind = ViewportPointerEventKind::Move;
	PointerButton button = PointerButton::Primary;
	bool hasPosition = false;
};

/** Passive presented observations, borrowed for the active UI frame. */
struct ViewportInputSnapshot {
	std::span<const ViewportPointerState> pointers{};
	std::span<const ViewportPointerEvent> events{};
};

namespace detail::renderer {
/** Borrowed input data for one synchronous common viewport callback. */
struct ViewportContextInput {
	std::span<const ViewportImageOccurrence> occurrences{};
	std::span<const ViewportPointerState> pointers{};
	std::span<const ViewportPointerEvent> events{};
};
} // namespace detail::renderer

/** Fit/crop-aware input result, including explicit letterbox/outside classification. */
struct ViewportInputPosition {
	Point2D world{};
	Point2D logical{};
	Point2D pixels{};
	bool inside = false;
};
/** Map an image-element-local UI position into the frozen viewport camera.
 * uiToPixelScale supplies the same per-axis drawable ratio used by image placement.
 * Singular cameras, invalid dimensions and overflowing results return explicit errors.
 */
[[nodiscard]] Result<ViewportInputPosition>
mapViewportInput(const ViewportMetrics& metrics, Point2D position,
				 LogicalExtent2D imageElementExtent, TextureFitMode fit,
				 Point2D uiToPixelScale = {1, 1}) noexcept;

namespace detail::renderer {
struct CommonViewportAccess;
class CommonViewportCompiler;
} // namespace detail::renderer

/** Preparation-only resource resolution; every successful call also declares the resource use. */
class ViewportResourceAccess {
public:
	/** Resolve an already registered image and retain its publication for this attempt. */
	[[nodiscard]] Result<ViewportImageUse> useImage(ResourceKey key) noexcept;
	/** Validate and retain a logical texture publication for this attempt. */
	[[nodiscard]] Result<ViewportImageUse> useTexture(const TextureRef& reference) noexcept;
	/** Resolve a predeclared producer's current output without exposing a frame-slot identity. */
	[[nodiscard]] Result<ViewportImageUse> useViewport(ViewportImageSource source) noexcept;
	/** Resolve an icon raster at the requested output resolution. */
	[[nodiscard]] Result<ViewportImageUse> useIcon(ResourceKey key,
												   PixelExtent requestedRasterExtent) noexcept;
	/** Retain a managed font publication. */
	[[nodiscard]] Result<ViewportFontUse> useFont(FontId face) noexcept;
	/** Validate managed catalogue identities and retain their atlas publication. */
	[[nodiscard]] Result<ViewportGlyphUse> useGlyphRun(const PositionedGlyphRun& run) noexcept;
	/** Resolve one managed glyph sample for typed primitive output. */
	[[nodiscard]] Result<ViewportGlyphSample> useGlyph(ManagedGlyphReference glyph) noexcept;

private:
	friend struct detail::renderer::CommonViewportAccess;
	friend class detail::renderer::CommonViewportCompiler;
	void* state_ = nullptr;
	Result<ViewportImageUse> (*image_)(void*, ResourceKey, PixelExtent, bool) noexcept = nullptr;
	Result<ViewportImageUse> (*texture_)(void*, const TextureRef&) noexcept = nullptr;
	Result<ViewportImageUse> (*viewport_)(void*, ViewportImageSource) noexcept = nullptr;
	Result<ViewportFontUse> (*font_)(void*, FontId) noexcept = nullptr;
	Result<ViewportGlyphUse> (*glyphs_)(void*, const PositionedGlyphRun&) noexcept = nullptr;
	void* glyphSampleState_ = nullptr;
	Result<ViewportGlyphSample> (*glyphSample_)(void*, ManagedGlyphReference) noexcept = nullptr;
	Status* failure_ = nullptr;
};

/** Immutable preparation context. Failures latch, including errors ignored by application code. */
class CommonViewportContext {
public:
	/** Observe the frozen metrics for this output version. */
	[[nodiscard]] const ViewportMetrics& metrics() const noexcept { return metrics_; }
	/** Resolve and declare resources before storage sealing. */
	[[nodiscard]] ViewportResourceAccess& resources() noexcept { return resources_; }
	/** Append commands in painter order; all borrowed nested data is consumed synchronously. */
	[[nodiscard]] Status draw(std::span<const ViewportCommand> commands) noexcept;
	/** Observe the first command or resource failure. */
	[[nodiscard]] Status status() const noexcept { return failure_; }

private:
	friend struct detail::renderer::CommonViewportAccess;
	friend class detail::renderer::CommonViewportCompiler;
	ViewportMetrics metrics_{};
	ViewportResourceAccess resources_{};
	Status failure_{};
	void* state_ = nullptr;
	Status (*draw_)(void*, std::span<const ViewportCommand>) noexcept = nullptr;
};

/** Fixed-capacity scratch borrowed from this compilation attempt. */
class ViewportPrimitiveBuffer {
public:
	/** Append a leaf without allocating, or latch a capacity failure. */
	[[nodiscard]] Status append(const ViewportPrimitive& primitive) noexcept;
	/** Append a complete range in painter order. */
	[[nodiscard]] Status append(std::span<const ViewportPrimitive> primitives) noexcept;
	/** Append one solid primitive. */
	[[nodiscard]] Status solid(const ViewportSolid& primitive) noexcept;
	/** Append one sampled image primitive. */
	[[nodiscard]] Status image(const ViewportTexturedSolid& primitive) noexcept;
	/** Append one positioned glyph primitive. */
	[[nodiscard]] Status glyph(const ViewportGlyph& primitive) noexcept;
	/** Number of initialized leaves and provisioned capacity for this attempt. */
	[[nodiscard]] size_t size() const noexcept { return size_; }
	[[nodiscard]] size_t capacity() const noexcept { return storage_.size(); }
	/** Observe the accumulated leaves through immediate callback-result ingestion. */
	[[nodiscard]] Result<std::span<const ViewportPrimitive>> finish() const noexcept;

private:
	friend class detail::renderer::CommonViewportCompiler;
	friend struct detail::renderer::CommonViewportAccess;
	std::span<ViewportPrimitive> storage_{};
	Status* failure_ = nullptr;
	size_t size_ = 0;
};

/** Request text using the same units as its world or surface placement. */
struct ViewportTextRequest {
	std::string_view text{};
	Point2D baseline{};
	std::optional<ViewportRect> surfaceClip{};
	FontId font = 0;
	float fontSize = 12;
	float letterSpacing = 0;
	uint32_t colorRgba8 = 0xffffffffu;
	ViewportSpace space = ViewportSpace::SurfacePixels;
};

/** Measurements in the requested placement's units. */
struct ViewportTextMetrics {
	ViewportRect inkBounds{};
	float advance = 0;
	float lineHeight = 0;
};

/** Checked preparation-scoped access to the selected text layout provider. */
class ViewportTextLayout {
public:
	/** Consume text synchronously and append positioned glyph leaves in provider order. */
	[[nodiscard]] Result<ViewportTextMetrics> append(ViewportPrimitiveBuffer& buffer,
														const ViewportTextRequest& request) noexcept;

private:
	friend class detail::renderer::CommonViewportCompiler;
	friend class ViewportContext;
	void* state_ = nullptr;
	Result<ViewportTextMetrics> (*append_)(void*, ViewportPrimitiveBuffer&,
											const ViewportTextRequest&) noexcept = nullptr;
	Status* failure_ = nullptr;
};

/** Typed common viewport preparation context. All borrowed views belong to this attempt. */
class ViewportContext {
public:
	/** Surface size selected after layout and drawable scaling. */
	[[nodiscard]] PixelExtent surfaceExtent() const noexcept { return camera_.pixelExtent; }
	/** Surface rectangle with its origin at the top-left edge. */
	[[nodiscard]] ViewportRect surfaceBounds() const noexcept;
	/** Frozen camera mapping for this output. */
	[[nodiscard]] const ViewportCameraSnapshot& camera() const noexcept { return camera_; }
	/** Camera-visible world rectangle in minimum-bound coordinates. */
	[[nodiscard]] ViewportRect worldSpaceBounds() const noexcept { return camera_.visibleBounds; }
	/** Checked conversions through the frozen camera, including configured world Y direction. */
	[[nodiscard]] Result<Point2D> worldToSurface(Point2D point) noexcept;
	[[nodiscard]] Result<ViewportRect> worldToSurface(ViewportRect bounds) noexcept;
	[[nodiscard]] Result<Point2D> surfaceToWorld(Point2D point) noexcept;
	/** Input snapshots for each image occurrence. */
	[[nodiscard]] std::span<const ViewportPointerState> pointers() const noexcept {
		return input_.pointers;
	}
	/** Ordered pointer events routed using accepted presentation state. */
	[[nodiscard]] std::span<const ViewportPointerEvent> pointerEvents() const noexcept {
		return input_.events;
	}
	/** Final image bounds, fit, clip and drawable ratio. */
	[[nodiscard]] std::span<const ViewportImageOccurrence> occurrences() const noexcept {
		return input_.occurrences;
	}
	/** Preprovisioned output scratch. */
	[[nodiscard]] ViewportPrimitiveBuffer& buffer() noexcept { return buffer_; }
	/** Resolve attempt-scoped resources. */
	[[nodiscard]] ViewportResourceAccess& resources() noexcept { return resources_; }
	/** Text helper when this producer enables it. */
	[[nodiscard]] ViewportTextLayout* textLayout() noexcept {
		return textLayout_.append_ ? &textLayout_ : nullptr;
	}
	/** Copy callback-local backing into attempt storage and return the accumulated leaves. */
	[[nodiscard]] Result<std::span<const ViewportPrimitive>>
	copyPrimitives(std::span<const ViewportPrimitive> primitives) noexcept;
	/** Observe the first checked operation that failed during this attempt. */
	[[nodiscard]] Status status() const noexcept { return failure_; }

private:
	friend class detail::renderer::CommonViewportCompiler;
	friend struct detail::renderer::CommonViewportAccess;
	ViewportCameraSnapshot camera_{};
	ViewportResourceAccess resources_{};
	ViewportPrimitiveBuffer buffer_{};
	ViewportTextLayout textLayout_{};
	detail::renderer::ViewportContextInput input_{};
	Status failure_{};
	void* state_ = nullptr;
};

/** Exact, nonthrowing boundary required of owned common viewport callbacks. */
template <typename Callback>
concept CommonViewportCallbackConcept =
	requires(Callback& callback, CommonViewportContext& context) {
		{ std::invoke(callback, context) } noexcept -> std::same_as<Status>;
	};

namespace detail::renderer {
/** Consume a result while the caller still owns its backing. */
struct ViewportPrimitiveSink {
	void* state = nullptr;
	Status (*consume)(void*, std::span<const ViewportPrimitive>) noexcept = nullptr;
	[[nodiscard]] Status operator()(std::span<const ViewportPrimitive> primitives) const noexcept {
		return consume(state, primitives);
	}
};

/** Borrow a typed callback and its payload from the current CPU request. */
struct CommonViewportInvocation {
	void* state = nullptr;
	Status (*invoke)(void*, ViewportContext&, ViewportPrimitiveSink) noexcept = nullptr;
};

/** Move-only type-erased CPU callback owner; graphics execution stays build-selected. */
template <typename Context, typename Return = Status>
class OwnedViewportCallback {
public:
	OwnedViewportCallback() = default;
	OwnedViewportCallback(OwnedViewportCallback&&) noexcept = default;
	OwnedViewportCallback& operator=(OwnedViewportCallback&&) noexcept = default;
	template <typename Callback>
		requires requires(Callback& callback, Context& context) {
			{ std::invoke(callback, context) } noexcept -> std::same_as<Return>;
		}
	[[nodiscard]] static OwnedViewportCallback create(Callback&& callback) {
		OwnedViewportCallback result{};
		result.callback_ =
			std::make_unique<Model<std::decay_t<Callback>>>(std::forward<Callback>(callback));
		return result;
	}
	[[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(callback_); }
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
	/** Size of the allocated callback object, excluding storage reached through its captures. */
	[[nodiscard]] std::size_t devOwnedBytes() const noexcept {
		return callback_ ? callback_->devOwnedBytes() : 0u;
	}
#endif
	[[nodiscard]] Return operator()(Context& context) noexcept {
		return callback_->invoke(context);
	}

private:
	struct Interface {
		virtual ~Interface() = default;
		[[nodiscard]] virtual Return invoke(Context&) noexcept = 0;
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
		[[nodiscard]] virtual std::size_t devOwnedBytes() const noexcept = 0;
#endif
	};
	template <typename Callback>
	struct Model final : Interface {
		explicit Model(Callback&& callback) : callback_(std::move(callback)) {}
		explicit Model(const Callback& callback) : callback_(callback) {}
		[[nodiscard]] Return invoke(Context& context) noexcept override {
			return std::invoke(callback_, context);
		}
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_MEMORY_LEVEL >= 2
		[[nodiscard]] std::size_t devOwnedBytes() const noexcept override { return sizeof(Model); }
#endif
		Callback callback_;
	};
	std::unique_ptr<Interface> callback_{};
};
using OwnedCommonViewportCallback = OwnedViewportCallback<CommonViewportContext>;
} // namespace detail::renderer
} // namespace FlowUi
