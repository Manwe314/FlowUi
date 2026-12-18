#pragma once

#include "FlowUi/Public/Contracts/input/InputEvents.hpp"
#include "FlowUi/Public/Contracts/renderer/GraphicsTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorSites.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ViewportId.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/Service/managers/types/FontTypes.hpp"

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

/** @addtogroup flowui_viewport_manager
 * @{
 */

/**
 * @brief Finite rectangle in the caller's coordinate space.
 *
 * The origin is the minimum corner. On a surface that is the top left, with pixels
 * increasing right and down. In world space the camera determines the vertical axis.
 */
struct ViewportRect {
	float x = 0; /**< Minimum horizontal coordinate. */
	float y = 0; /**< Minimum vertical coordinate. */
	float width = 0; /**< Nonnegative horizontal span. */
	float height = 0; /**< Nonnegative vertical span. */
};
/**
 * @brief Axis-aligned mapping applied before output scaling.
 *
 * Use finite values. Rendering accepts nonnegative scale followed by translation.
 * Inverse input mapping requires a nonsingular transform.
 */
struct ViewportTransform {
	float xx = 1; /**< Horizontal scale. */
	float xy = 0; /**< Y contribution to X. Rendering requires zero. */
	float yx = 0; /**< X contribution to Y. Rendering requires zero. */
	float yy = 1; /**< Vertical scale. */
	float tx = 0; /**< Horizontal offset in destination units. */
	float ty = 0; /**< Vertical offset in destination units. */
};
/** @brief Immutable camera settings captured for one preparation attempt. */
struct ViewportView {
	ViewportTransform worldToLogical{}; /**< World mapping applied after local transforms. */
};
/** @brief Output dimensions and camera mapping after drawable scaling. */
struct ViewportMetrics {
	ViewportView view{}; /**< Camera frozen for this output. */
	LogicalExtent2D logicalExtent{}; /**< Coordinate dimensions before scaling to the surface. */
	PixelExtent pixelExtent{}; /**< Selected target size in drawable pixels. */
	uint64_t targetGeneration = 0; /**< Generation of the backing target allocation. */
	uint64_t revision = 0; /**< Producer configuration revision used for this mapping. */
};
/** @brief Persistent producer reference. Removal/recreation never retargets an old identity. */
struct ViewportImageSource {
	WindowId window = InvalidWindowId; /**< Window owning the producer. */
	ViewportId producer{}; /**< Slot and generation of the registered producer. */
	uint64_t storageDomainIdentity = 0; /**< Storage domain in which the identity is meaningful. */
};
/**
 * @brief Window-local identity for an explicitly scheduled production request.
 *
 * Poll through the issuing manager. releaseProduction() invalidates all copies
 * and frees the record. The ticket itself owns neither the job nor its output.
 */
struct ViewportProductionTicket {
	uint64_t value = 0; /**< Nonzero request number within the manager. */
	uint64_t storageDomainIdentity = 0; /**< Storage domain of the issuing manager. */
	WindowId window = InvalidWindowId; /**< Window whose manager tracks the request. */
	/** @brief Test the identity fields. A released ticket can still pass this check. */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return value != 0 && storageDomainIdentity != 0 && window != InvalidWindowId;
	}
	/** @brief Compare request number, storage domain and window. */
	[[nodiscard]] constexpr bool
	operator==(const ViewportProductionTicket&) const noexcept = default;
};
/** @brief Progress of one ticket. Polling can succeed for every state, including Failed. */
enum class ViewportProductionState : uint8_t {
	Pending, /**< Queued or being planned, without submission evidence. */
	Accepted, /**< Submitted. Execution can still be in flight. */
	Completed, /**< The completed serial covers this submission. */
	Canceled, /**< Canceled before submission, including removal of a bound producer. */
	Failed /**< Production failed. Inspect ViewportProductionSnapshot::error. */
};
/**
 * @brief Execution evidence returned by ViewPortManager::pollProduction().
 *
 * Extent, generation, content revision, serial and frame epoch describe the actual
 * submission only in Accepted and Completed. A ticket does not preserve an immutable
 * copy of the pixels, which later production can replace.
 */
struct ViewportProductionSnapshot {
	ViewportImageSource source{}; /**< Requested root producer generation. */
	FlowUiError error{}; /**< Cause of failure or producer removal, otherwise ErrorCode::None. */
	PixelExtent extent{}; /**< Output dimensions in pixels after selection and limits. */
	uint64_t targetGeneration = 0; /**< Allocation generation used for the submission. */
	uint64_t contentRevision = 0; /**< Revision of the content in the selected output slot. */
	uint64_t submissionSerial = 0; /**< Storage submission serial used to check completion. */
	uint64_t frameEpoch = 0; /**< Frame attempt that submitted the output. */
	/** @brief Latest observed scheduling or execution outcome. */
	ViewportProductionState state = ViewportProductionState::Pending;
};
/** @brief Producer edges copied during registration and validated before preparation callbacks run. */
struct ViewportInputSet {
	/** @brief Same-window dependencies borrowed through registration or setInputs(). */
	std::span<const ViewportImageSource> viewports{};
};
/**
 * @brief Select output resolution independently of logical coordinates.
 *
 * The initial inferred size is one pixel per axis. Each measured UI dimension rounds
 * up to a multiple of eight drawable pixels, with a minimum of eight. Offscreen
 * production may request explicit dimensions. Fixed sizes require a matching extent.
 */
enum class ViewportSizingPolicy : uint8_t {
	FollowLargestUiUse, /**< Size each axis from demand after drawable scaling. */
	FixedPixels /**< Keep the configured positive pixel dimensions, subject to the limit policy. */
};
/** @brief Handling of output requests exceeding the selected device's dimensions. */
enum class ViewportLimitPolicy : uint8_t {
	Reject, /**< Fail a request that exceeds either dimension. */
	ClampToCapabilities /**< Reduce each oversized dimension to its supported maximum. */
};

/** @brief Shared UI settings for an output produced through a renderer's native extension. */
struct NativeViewportUiSettings {
	ViewportInputSet inputs{}; /**< Upstream producers copied during registration. */
	PixelExtent pixelExtent{}; /**< Both axes positive for FixedPixels or both zero for inferred sizing. */
	/** @brief Keep each axis unchanged for differences up to the larger of this value and 4 pixels. */
	uint32_t resizeHysteresisPixels = 4;
	/** @brief Select fixed or inferred output dimensions. */
	ViewportSizingPolicy sizingPolicy = ViewportSizingPolicy::FollowLargestUiUse;
	/** @brief Response to dimensions beyond the device limit. */
	ViewportLimitPolicy limitPolicy = ViewportLimitPolicy::Reject;
};

/** @brief SDK-independent viewport capability of the selected window renderer. */
struct ViewportCapabilities {
	PixelExtent maximumExtent{}; /**< Maximum drawable width and height in pixels. */
	bool nativeViewports = false; /**< Whether the selected renderer exposes native viewport support. */
};
/** @brief Sampled color reconstruction required by the common material profile. */
enum class ViewportSampling : uint8_t {
	LinearClamp, /**< Interpolate adjacent texels and clamp to the image edge. */
	NearestClamp /**< Select the nearest texel and clamp to the image edge. */
};
/**
 * @brief Bound per-attempt storage reserved before a common callback runs.
 *
 * Invalid capacities fail registration. Exhausting an arena fails preparation
 * instead of publishing a partial output.
 */
struct ViewportPreparationLimits {
	/** @brief Primitive capacity from 1 to 1,048,576, including typed scratch. */
	uint32_t maximumPrimitives = 16384;
	uint32_t maximumResources = 2048; /**< Resource table capacity from 1 to 65,536 entries. */
};
/** @brief Native-independent common viewport configuration. */
struct ViewPortCreateInfo {
	/** @brief Linear premultiplied RGBA in [0, 1]. Each RGB channel must be at most alpha. */
	std::array<float, 4> clearColor{0, 0, 0, 0};
	ViewportView view{}; /**< Camera applied before the logical-to-pixel scale. */
	LogicalExtent2D logicalExtent{}; /**< Two positive logical dimensions, or both zero to follow pixels. */
	ViewportInputSet inputs{}; /**< Upstream producers copied during registration. */
	PixelExtent pixelExtent{}; /**< Both axes positive for FixedPixels or both zero for inferred sizing. */
	ViewportPreparationLimits preparationLimits{}; /**< Per-attempt command and resource capacities. */
	/** @brief Select fixed or inferred output dimensions. */
	ViewportSizingPolicy sizingPolicy = ViewportSizingPolicy::FollowLargestUiUse;
	/** @brief Response to dimensions beyond the device limit. */
	ViewportLimitPolicy limitPolicy = ViewportLimitPolicy::Reject;
	/** @brief Keep each axis unchanged for differences up to the larger of this value and 4 pixels. */
	uint32_t resizeHysteresisPixels = 4;
	/** @brief Required for common producers. Native passes can preserve prior contents. */
	bool clearEveryFrame = true;
};

/** @brief Direction of the world vertical axis. Surface pixels always increase downwards. */
enum class ViewportWorldYAxis : uint8_t {
	Down, /**< Positive world Y points toward the bottom edge. */
	Up /**< Positive world Y points toward the top edge. */
};
/** @brief Resolve each extent independently, or expand two fixed extents to preserve aspect. */
enum class ViewportCameraAspect : uint8_t {
	Stretch, /**< Scale each world axis independently. */
	Expand /**< Show at least both positive extents at unit zoom, using a uniform scale. */
};

/**
 * @brief Camera centered on a world position, resolved against the selected surface.
 *
 * Stretch substitutes the surface pixel count for each zero extent. Expand needs
 * two positive extents and extends the visible range on one axis to preserve aspect.
 * Zoom multiplies the resulting scale.
 */
struct ViewportCamera {
	Point2D center{}; /**< Finite world point shown at the surface center. */
	LogicalExtent2D viewExtent{}; /**< Requested world width and height before zoom. */
	float zoom = 1; /**< Finite positive magnification. Values above one reveal less of the world. */
	/** @brief Resolution rule for the requested world dimensions. */
	ViewportCameraAspect aspect = ViewportCameraAspect::Stretch;
};

/**
 * @brief Camera shared by rendering and input for one selected surface.
 *
 * Positions may fall outside the surface. Conversions fail for nonfinite or
 * unrepresentable results. Surface coordinates start at the top left.
 */
struct ViewportCameraSnapshot {
	double scaleX = 1; /**< Horizontal surface pixels per world unit. */
	double scaleY = 1; /**< Positive vertical pixels per world unit, before axis direction. */
	uint64_t configurationRevision = 0; /**< Producer settings revision at resolution. */
	ViewportCamera requested{}; /**< Original world camera including zoom. */
	ViewportRect visibleBounds{}; /**< World rectangle visible after aspect and zoom. */
	PixelExtent pixelExtent{}; /**< Output width and height in pixels. */
	ViewportWorldYAxis worldYAxis = ViewportWorldYAxis::Down; /**< Direction of positive world Y. */

	/** @brief Project a finite world point into fractional surface pixels. */
	[[nodiscard]] Result<Point2D> worldToSurface(Point2D point) const noexcept;
	/**
	 * @brief Map world bounds to an upright surface rectangle.
	 * Negative extents, overflow and positive dimensions that round to zero fail.
	 */
	[[nodiscard]] Result<ViewportRect> worldToSurface(ViewportRect bounds) const noexcept;
	/** @brief Invert fractional surface pixels to world coordinates, including Y orientation. */
	[[nodiscard]] Result<Point2D> surfaceToWorld(Point2D point) const noexcept;
};

/** @brief Settings for a typed common producer. Clear color is linear premultiplied RGBA. */
struct CommonViewportSettings {
	ViewportCamera camera{}; /**< World camera resolved after target size selection. */
	/** @brief Linear premultiplied RGBA in [0, 1]. Each RGB channel must be at most alpha. */
	std::array<float, 4> clearColor{0, 0, 0, 0};
	ViewportInputSet inputs{}; /**< Upstream producers copied during registration. */
	/** @brief Both axes positive for FixedPixels or both zero for inferred sizing. */
	PixelExtent fixedPixelExtent{};
	ViewportPreparationLimits preparationLimits{}; /**< Per-attempt command and resource capacities. */
	/** @brief Select fixed or inferred output dimensions. */
	ViewportSizingPolicy sizingPolicy = ViewportSizingPolicy::FollowLargestUiUse;
	/** @brief Response to dimensions beyond the device limit. */
	ViewportLimitPolicy limitPolicy = ViewportLimitPolicy::Reject;
	/** @brief Keep each axis unchanged for differences up to the larger of this value and 4 pixels. */
	uint32_t resizeHysteresisPixels = 4;
	/** @brief Vertical direction for world placement and inverse mapping. */
	ViewportWorldYAxis worldYAxis = ViewportWorldYAxis::Down;
	bool enableTextLayout = true; /**< Request a text layout helper for the preparation callback. */
};

/** @brief Placement and pointer behavior for one occurrence of the output in Clay. */
struct ViewportPresentation {
	/** @brief Image fitting policy shared by drawing and hit testing. */
	TextureFitMode fit = TextureFitMode::Contain;
	/** @brief Keep routing the pressed pointer outside this occurrence until release or cancellation. */
	bool capturePointerOnPress = true;
};

/**
 * @brief Sampled publication valid for one preparation attempt.
 *
 * Keep logical keys across frames and resolve them again. The texture's normalized
 * UV bounds identify the sampled region from left/top to right/bottom. Color samples
 * are linear and premultiplied by alpha.
 */
class ViewportImageUse {
public:
	/** @brief Create an empty token without a sampled publication. */
	ViewportImageUse() noexcept = default;
	/** @brief Observe the resolved publication without changing its preparation authority. */
	[[nodiscard]] const TextureRef& texture() const noexcept { return texture_; }
	/** @brief Test for an initialized attempt and texture. Drawing checks the attempt identity. */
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
/** @brief Caller-positioned glyph in viewport coordinates. No shaping is performed during rendering. */
struct PositionedGlyph {
	ManagedGlyphReference glyph{}; /**< Face generation, metrics revision and catalogue entry to sample. */
	ViewportRect bounds{}; /**< Destination rectangle under the current transform. */
};
/** @brief Borrowed placement input, copied into the candidate frame when drawn. */
struct PositionedGlyphRun {
	/** @brief Placements borrowed through the draw call, in painter order. */
	std::span<const PositionedGlyph> glyphs{};
	/** @brief Straight sRGB color, with red in the low byte and alpha in the high byte. */
	uint32_t colorRgba8 = 0xffffffffu;
};
/** @brief Attempt-scoped retained font atlas publication. */
class ViewportFontUse {
public:
	/** @brief Create an empty token without a font publication. */
	ViewportFontUse() noexcept = default;
	/** @brief Read the revision of the retained face metrics. */
	[[nodiscard]] uint64_t metricsRevision() const noexcept { return metricsRevision_; }
	/** @brief Read the managed face identity used for this attempt. */
	[[nodiscard]] FontId face() const noexcept { return face_; }
	/** @brief Test whether the token was initialized by a preparation attempt. */
	[[nodiscard]] explicit operator bool() const noexcept { return attempt_ != 0; }

private:
	friend struct detail::renderer::CommonViewportAccess;
	ViewportFontUse(uint64_t attempt, uint64_t revision, FontId face) noexcept
		: attempt_(attempt), metricsRevision_(revision), face_(face) {}
	uint64_t attempt_ = 0;
	uint64_t metricsRevision_ = 0;
	FontId face_ = 0;
};
/** @brief Attempt-scoped positioned glyph input. */
class ViewportGlyphUse {
public:
	/** @brief Create an empty token without glyph placements. */
	ViewportGlyphUse() noexcept = default;
	/** @brief Placements remain borrowed until draw snapshots their current contents. */
	[[nodiscard]] const PositionedGlyphRun& run() const noexcept { return run_; }
	/** @brief Test for an assigned attempt. Each draw must use the current attempt. */
	[[nodiscard]] explicit operator bool() const noexcept { return attempt_ != 0; }

private:
	friend struct detail::renderer::CommonViewportAccess;
	friend class detail::renderer::CommonViewportCompiler;
	ViewportGlyphUse(PositionedGlyphRun run, uint64_t attempt) noexcept
		: run_(run), attempt_(attempt) {}
	PositionedGlyphRun run_{};
	uint64_t attempt_ = 0;
};

/** @brief One sampled glyph valid only for the current preparation attempt. */
class ViewportGlyphSample {
public:
	/** @brief Construct an empty sample. */
	ViewportGlyphSample() noexcept = default;
	/** @brief Test for an assigned attempt. Emission checks it against the current attempt. */
	[[nodiscard]] explicit operator bool() const noexcept { return attempt_ != 0; }

private:
	friend class detail::renderer::CommonViewportCompiler;
	std::array<float, 4> uv_{};
	uint64_t attempt_ = 0;
	uint32_t atlasLayer_ = 0;
	float distanceRange_ = 0;
};

/** @brief World coordinates are camera mapped. Surface pixels bypass the camera. */
enum class ViewportSpace : uint8_t {
	World, /**< Place in camera-relative world units. */
	SurfacePixels /**< Use fractional pixels measured right and down from the surface's top left. */
};

/** @brief A rectangle with an optional clip in surface pixels. */
struct ViewportPlacement {
	ViewportRect bounds{}; /**< Destination rectangle in the selected space. */
	/** @brief Optional per-primitive clip intersected with the surface in pixel coordinates. */
	std::optional<ViewportRect> surfaceClip{};
	ViewportSpace space = ViewportSpace::World; /**< Units of bounds, border thicknesses and radii. */
};

/**
 * @brief Nonnegative corner radii in placement units, indexed by visual position.
 *
 * Rounded world geometry requires uniform camera scale. Oversized radii shrink
 * proportionally until adjacent corners fit each side.
 */
struct ViewportCorners {
	float topLeft = 0; /**< Upper-left radius. */
	float topRight = 0; /**< Upper-right radius. */
	float bottomRight = 0; /**< Lower-right radius. */
	float bottomLeft = 0; /**< Lower-left radius. */
};

/** @brief Inside border widths on the visual surface sides, measured in the primitive's space. */
struct ViewportEdges {
	float left = 0; /**< Left edge thickness. */
	float top = 0; /**< Top edge thickness. */
	float right = 0; /**< Right edge thickness. */
	float bottom = 0; /**< Bottom edge thickness. */
};

/**
 * @brief Rounded fill followed by an optional inside border.
 *
 * Packed RGBA colors use straight sRGB, with red in the low byte and alpha in the
 * high byte. A zero alpha suppresses the corresponding fill or border.
 */
struct ViewportSolid {
	ViewportPlacement placement{}; /**< Destination, coordinate space and optional clip. */
	ViewportCorners cornerRadii{}; /**< Radii in visual order for the outer shape. */
	ViewportEdges borderWidths{}; /**< Nonnegative inside widths, zero to omit a side. */
	uint32_t fillRgba8 = 0xffffffffu; /**< Interior color. */
	uint32_t borderRgba8 = 0; /**< Border color shared by all sides. */
};

/** @brief Managed image fitted within a destination and optionally masked by its rounded corners. */
struct ViewportTexturedSolid {
	ViewportImageUse image{}; /**< Publication resolved in this preparation attempt. */
	ViewportPlacement placement{}; /**< Destination and optional surface clip. */
	ViewportCorners cornerRadii{}; /**< Rounded mask applied to the destination. */
	uint32_t tintRgba8 = 0xffffffffu; /**< Straight sRGB RGBA multiplier. White leaves color unchanged. */
	/** @brief Texel filter to use within the resolved UV region. */
	ViewportSampling sampling = ViewportSampling::LinearClamp;
	TextureFitMode fit = TextureFitMode::Stretch; /**< Fit or crop the source region to the destination. */
};

/** @brief One already positioned glyph with upright sampling in either world orientation. */
struct ViewportGlyph {
	ViewportPlacement placement{}; /**< Positioned glyph quad and optional surface clip. */
	ViewportGlyphSample glyph{}; /**< Atlas sample resolved during this attempt. */
	uint32_t colorRgba8 = 0xffffffffu; /**< Straight sRGB RGBA ink color. */
};

/** @brief Flat value emitted into an ordered, contiguous common viewport output. */
using ViewportPrimitive = std::variant<ViewportSolid, ViewportTexturedSolid, ViewportGlyph>;

/** @brief Return the overlap in one space. Disjoint or touching rectangles have zero area. */
[[nodiscard]] ViewportRect intersection(ViewportRect first, ViewportRect second) noexcept;
/** @brief Check overlap in one space. Touching edges have no area. */
[[nodiscard]] bool intersects(ViewportRect first, ViewportRect second) noexcept;

/**
 * @brief Draw a filled or outlined rectangle under the current transform.
 *
 * Widths and radii use local units and must be finite and nonnegative. Rounded
 * rectangles require equal horizontal and vertical output scales.
 */
struct ViewportRectangle {
	ViewportRect bounds{}; /**< Local outer rectangle. */
	std::array<float, 4> cornerRadii{}; /**< Radii clockwise from the top left. */
	std::array<float, 4> borderWidths{}; /**< Widths in left, top, right, bottom order. */
	uint32_t colorRgba8 = 0xffffffffu; /**< Straight sRGB RGBA fill or outline color. */
	bool border = false; /**< True selects the border only. False fills the shape. */
};
/** @brief Image placement using a resource declaration from this preparation attempt. */
struct ViewportImage {
	ViewportImageUse image{}; /**< Current attempt's sampled publication and normalized UV bounds. */
	ViewportRect bounds{}; /**< Local destination filled by the source UV region. */
	uint32_t tintRgba8 = 0xffffffffu; /**< Straight sRGB RGBA multiplier. */
	/** @brief Texel reconstruction filter at the destination. */
	ViewportSampling sampling = ViewportSampling::LinearClamp;
};
/** @brief Pushes a local transform, composed with the frozen camera. */
struct ViewportPushTransform {
	/** @brief Local mapping applied before the parent transform, camera and output scale. */
	ViewportTransform transform{};
};
/** @brief Pops the most recently pushed local transform. */
struct ViewportPopTransform {};
/** @brief Pushes a rectangular clip in the current axis-aligned coordinate mapping. */
struct ViewportPushClip {
	ViewportRect bounds{}; /**< Local bounds mapped at push time and intersected with the enclosing clip. */
};
/** @brief Pops the most recently pushed clip. */
struct ViewportPopClip {};
/**
 * @brief Commands processed in painter order across draw calls in a single callback.
 *
 * Balance the independent transform and clip stacks before returning. A pop without
 * a matching push or stack exhaustion fails preparation.
 */
using ViewportCommand =
	std::variant<ViewportRectangle, ViewportImage, ViewportGlyphUse, ViewportPushTransform,
				 ViewportPopTransform, ViewportPushClip, ViewportPopClip>;

/** @brief One occurrence of a producer's image in the current Clay layout. */
struct ViewportImageOccurrence {
	ViewportRect bounds{}; /**< Image element rectangle in window layout units before fitting. */
	ViewportRect clip{}; /**< Visible intersection with enclosing clips in window layout units. */
	Point2D uiToPixelScale{1, 1}; /**< Drawable pixels per layout unit on each axis. */
	uint32_t occurrence = 0; /**< Clay element ID distinguishing this use of the producer. */
	/** @brief Fitting policy used for rendering and input mapping. */
	TextureFitMode fit = TextureFitMode::Contain;
	bool captureOnPress = true; /**< Whether a press starts pointer capture for this occurrence. */
};

/** @brief Pointer identity is independent of the UI element and producer. */
struct ViewportPointerIdentity {
	InputDeviceId device = 0; /**< Originating input device. */
	InputSourceId source = 0; /**< Independent source on that device. */
	InputContactId contact = 0; /**< Contact for the lifetime of a touch or pen interaction. */
	PointerKind kind = PointerKind::Mouse; /**< Mouse, pen, touch or virtual pointer family. */
	/** @brief Compare device, source, contact and kind together. */
	[[nodiscard]] constexpr bool operator==(const ViewportPointerIdentity&) const noexcept = default;
};

/** @brief Mapping from a particular presented or candidate viewport occurrence. */
struct ViewportMappedPosition {
	Point2D surface{}; /**< Fractional surface pixels, including positions outside the image. */
	Point2D world{}; /**< Surface position mapped through this occurrence's inverse camera. */
	uint64_t configurationRevision = 0; /**< Configuration revision of the camera used for mapping. */
	uint64_t contentRevision = 0; /**< Image revision associated with that mapping. */
	/** @brief True within the fitted image, effective clip and source window. */
	bool inside = false;
};

/** @brief Current pointer state mapped through both available presentation snapshots. */
struct ViewportPointerState {
	/** @brief Mapping of the current pointer through the previous accepted image, if available. */
	std::optional<ViewportMappedPosition> presentedPosition{};
	/** @brief Mapping through the candidate image, available only during preparation. */
	std::optional<ViewportMappedPosition> candidatePosition{};
	ViewportPointerIdentity pointer{}; /**< Input device, source, contact and family. */
	ViewportId producer{}; /**< Producer generation being observed. */
	uint32_t occurrence = 0; /**< Clay ID of the image occurrence being observed. */
	/** @brief Held buttons, using the ordinal of PointerButton as the bit index. */
	uint8_t buttons = 0;
	bool captured = false; /**< True while this occurrence holds capture for the pointer. */
	bool routedToOccurrence = false; /**< True if capture or hit testing routes the pointer here. */
};

/** @brief Input transition routed to a previously presented image occurrence. */
enum class ViewportPointerEventKind : uint8_t {
	Move, /**< Pointer motion, including captured motion outside the image. */
	Press, /**< Button down, optionally establishing capture. */
	Release, /**< Button up, ending matching capture even outside the image. */
	Scroll, /**< Scroll displacement routed to this occurrence. */
	Cancel /**< Capture interrupted. Abandon the gesture without activating it. */
};

/** @brief An ordered input observation mapped against the last accepted presentation. */
struct ViewportPointerEvent {
	/** @brief Mapping through the accepted occurrence when available. */
	std::optional<ViewportMappedPosition> presentedPosition{};
	ViewportPointerIdentity pointer{}; /**< Originating pointer identity. */
	Point2D position{}; /**< Window layout coordinates when hasPosition is true. */
	Point2D scroll{}; /**< Scroll delta after sensitivity and layout scaling. */
	/** @brief Monotonic order within the owning window's viewport input stream. */
	uint64_t sequence = 0;
	ViewportId producer{}; /**< Producer generation that received this event. */
	uint32_t occurrence = 0; /**< Clay ID of the routed image occurrence. */
	/** @brief Transition represented by this event. */
	ViewportPointerEventKind kind = ViewportPointerEventKind::Move;
	/** @brief Affected button for press, release or cancellation. */
	PointerButton button = PointerButton::Primary;
	/** @brief Whether position is available, including a captured pointer's last known point. */
	bool hasPosition = false;
};

/** @brief Passive presented observations, borrowed for the active UI frame. */
struct ViewportInputSnapshot {
	/** @brief Current pointer states for the requested occurrence. */
	std::span<const ViewportPointerState> pointers{};
	/** @brief Transitions for that occurrence in sequence order. */
	std::span<const ViewportPointerEvent> events{};
};

namespace detail::renderer {
/** @brief Borrowed input data for one synchronous common viewport callback. */
struct ViewportContextInput {
	std::span<const ViewportImageOccurrence> occurrences{};
	std::span<const ViewportPointerState> pointers{};
	std::span<const ViewportPointerEvent> events{};
};
} // namespace detail::renderer

/** @brief Fit/crop-aware input result, including explicit letterbox/outside classification. */
struct ViewportInputPosition {
	Point2D world{}; /**< World point after inverse camera projection. */
	Point2D logical{}; /**< Fitted point before inverse camera projection. */
	Point2D pixels{}; /**< Unclamped fractional output pixels from the top left. */
	bool inside = false; /**< True inside both element and image, excluding right and bottom edges. */
};
/**
 * @brief Map a UI point relative to the image element's top left through fit and camera.
 *
 * Use positive dimensions and the same per-axis drawable scale as image placement.
 * A point in a letterbox margin succeeds with inside false. Invalid extents, singular
 * cameras and unrepresentable results fail.
 */
[[nodiscard]] Result<ViewportInputPosition>
mapViewportInput(const ViewportMetrics& metrics, Point2D position,
				 LogicalExtent2D imageElementExtent, TextureFitMode fit,
				 Point2D uiToPixelScale = {1, 1}) noexcept;

namespace detail::renderer {
struct CommonViewportAccess;
class CommonViewportCompiler;
} // namespace detail::renderer

/** @brief Resolve resources during preparation. Each success declares a use. */
class ViewportResourceAccess {
public:
	/** @brief Resolve an already registered image and retain its publication for this attempt. */
	[[nodiscard]] Result<ViewportImageUse> useImage(ResourceKey key) noexcept;
	/** @brief Validate and retain a logical texture publication for this attempt. */
	[[nodiscard]] Result<ViewportImageUse> useTexture(const TextureRef& reference) noexcept;
	/** @brief Resolve a predeclared producer's current output without exposing a frame-slot identity. */
	[[nodiscard]] Result<ViewportImageUse> useViewport(ViewportImageSource source) noexcept;
	/** @brief Resolve an icon raster at the requested output resolution. */
	[[nodiscard]] Result<ViewportImageUse> useIcon(ResourceKey key,
												   PixelExtent requestedRasterExtent) noexcept;
	/** @brief Retain a managed font publication. */
	[[nodiscard]] Result<ViewportFontUse> useFont(FontId face) noexcept;
	/**
	 * @brief Validate glyph identities against the active font and retain its atlas.
	 * Keep the placement span alive through draw(), which snapshots the glyphs.
	 */
	[[nodiscard]] Result<ViewportGlyphUse> useGlyphRun(const PositionedGlyphRun& run) noexcept;
	/** @brief Resolve one managed glyph sample for typed primitive output. */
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

/** @brief Immutable preparation context. Failures latch, including errors ignored by application code. */
class CommonViewportContext {
public:
	/** @brief Observe the frozen metrics for this output version. */
	[[nodiscard]] const ViewportMetrics& metrics() const noexcept { return metrics_; }
	/** @brief Resolve and declare resources before storage sealing. */
	[[nodiscard]] ViewportResourceAccess& resources() noexcept { return resources_; }
	/** @brief Append commands in painter order and consume borrowed inputs synchronously. */
	[[nodiscard]] Status draw(std::span<const ViewportCommand> commands) noexcept;
	/** @brief Observe the first command or resource failure. */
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

/**
 * @brief Fixed-capacity storage borrowed for this compilation attempt.
 *
 * Each append copies its input. Exceeding capacity latches StorageCapacityExceeded
 * and invalidates the attempt even if the caller ignores the failure.
 */
class ViewportPrimitiveBuffer {
public:
	/** @brief Append a leaf without allocating, or latch a capacity failure. */
	[[nodiscard]] Status append(const ViewportPrimitive& primitive) noexcept;
	/** @brief Append a complete range in painter order. */
	[[nodiscard]] Status append(std::span<const ViewportPrimitive> primitives) noexcept;
	/** @brief Append one solid primitive. */
	[[nodiscard]] Status solid(const ViewportSolid& primitive) noexcept;
	/** @brief Append one sampled image primitive. */
	[[nodiscard]] Status image(const ViewportTexturedSolid& primitive) noexcept;
	/** @brief Append one positioned glyph primitive. */
	[[nodiscard]] Status glyph(const ViewportGlyph& primitive) noexcept;
	/** @brief Number of primitives appended so far. */
	[[nodiscard]] size_t size() const noexcept { return size_; }
	/** @brief Total primitive slots, including those already filled. */
	[[nodiscard]] size_t capacity() const noexcept { return storage_.size(); }
	/**
	 * @brief Return the accumulated span for immediate ingestion or the latched failure.
	 * The backing belongs to this attempt and may be reused after ingestion.
	 */
	[[nodiscard]] Result<std::span<const ViewportPrimitive>> finish() const noexcept;

private:
	friend class detail::renderer::CommonViewportCompiler;
	friend struct detail::renderer::CommonViewportAccess;
	std::span<ViewportPrimitive> storage_{};
	Status* failure_ = nullptr;
	size_t size_ = 0;
};

/** @brief Request text using the same units as its world or surface placement. */
struct ViewportTextRequest {
	std::string_view text{}; /**< UTF-8 input borrowed only during append(). */
	Point2D baseline{}; /**< Origin of the first line's baseline in the requested space. */
	std::optional<ViewportRect> surfaceClip{}; /**< Optional clip in surface pixels applied to each glyph. */
	FontId font = 0; /**< Managed face available to this preparation attempt. */
	float fontSize = 12; /**< Finite positive size in placement units. */
	float letterSpacing = 0; /**< Finite nonnegative additional spacing in placement units. */
	uint32_t colorRgba8 = 0xffffffffu; /**< Straight sRGB RGBA ink color. */
	/** @brief Units of the baseline, size and returned measurements. */
	ViewportSpace space = ViewportSpace::SurfacePixels;
};

/** @brief Measurements in the requested placement's units. */
struct ViewportTextMetrics {
	/** @brief Union of positioned glyph bounds before clipping, empty at the baseline if no ink. */
	ViewportRect inkBounds{};
	float advance = 0; /**< Horizontal advance reported by layout. */
	float lineHeight = 0; /**< Height of a line in placement units. */
};

/** @brief Checked preparation-scoped access to the selected text layout provider. */
class ViewportTextLayout {
public:
	/**
	 * @brief Lay out text synchronously into this context's buffer in glyph order.
	 *
	 * Use the current callback's buffer. Invalid text, missing fonts, invalid geometry
	 * or insufficient capacity fail the attempt.
	 */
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

/**
 * @brief Prepare one typed output against a frozen camera and input snapshot.
 *
 * Borrowed views, scratch and sampled resources belong to this attempt. Mapping,
 * resource and buffer errors latch in status() and fail the output even if ignored.
 */
class ViewportContext {
public:
	/** @brief Surface size selected after layout and drawable scaling. */
	[[nodiscard]] PixelExtent surfaceExtent() const noexcept { return camera_.pixelExtent; }
	/** @brief Surface rectangle with its origin at the top-left edge. */
	[[nodiscard]] ViewportRect surfaceBounds() const noexcept;
	/** @brief Frozen camera mapping for this output. */
	[[nodiscard]] const ViewportCameraSnapshot& camera() const noexcept { return camera_; }
	/** @brief Camera-visible world rectangle in minimum-bound coordinates. */
	[[nodiscard]] ViewportRect worldSpaceBounds() const noexcept { return camera_.visibleBounds; }
	/** @brief Map a world point to fractional pixels. Nonfinite or overflowing results fail. */
	[[nodiscard]] Result<Point2D> worldToSurface(Point2D point) noexcept;
	/**
	 * @brief Map world bounds to an upright surface rectangle.
	 * Invalid extents, overflow or collapse of a positive dimension to zero fail.
	 */
	[[nodiscard]] Result<ViewportRect> worldToSurface(ViewportRect bounds) noexcept;
	/** @brief Invert surface pixels to world units. Nonfinite or overflowing results fail. */
	[[nodiscard]] Result<Point2D> surfaceToWorld(Point2D point) noexcept;
	/** @brief Input snapshots for each image occurrence. */
	[[nodiscard]] std::span<const ViewportPointerState> pointers() const noexcept {
		return input_.pointers;
	}
	/** @brief Ordered pointer events routed using accepted presentation state. */
	[[nodiscard]] std::span<const ViewportPointerEvent> pointerEvents() const noexcept {
		return input_.events;
	}
	/** @brief Final image bounds, fit, clip and drawable ratio. */
	[[nodiscard]] std::span<const ViewportImageOccurrence> occurrences() const noexcept {
		return input_.occurrences;
	}
	/** @brief Preprovisioned output scratch. */
	[[nodiscard]] ViewportPrimitiveBuffer& buffer() noexcept { return buffer_; }
	/** @brief Resolve attempt-scoped resources. */
	[[nodiscard]] ViewportResourceAccess& resources() noexcept { return resources_; }
	/** @brief Text helper when this producer enables it. */
	[[nodiscard]] ViewportTextLayout* textLayout() noexcept {
		return textLayout_.append_ ? &textLayout_ : nullptr;
	}
	/** @brief Copy callback-local backing into attempt storage and return the accumulated leaves. */
	[[nodiscard]] Result<std::span<const ViewportPrimitive>>
	copyPrimitives(std::span<const ViewportPrimitive> primitives) noexcept;
	/** @brief Observe the first checked operation that failed during this attempt. */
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

/** @brief Exact, nonthrowing boundary required of owned common viewport callbacks. */
template <typename Callback>
concept CommonViewportCallbackConcept =
	requires(Callback& callback, CommonViewportContext& context) {
		{ std::invoke(callback, context) } noexcept -> std::same_as<Status>;
	};

namespace detail::renderer {
/** @brief Consume a result while the caller still owns its backing. */
struct ViewportPrimitiveSink {
	void* state = nullptr;
	Status (*consume)(void*, std::span<const ViewportPrimitive>) noexcept = nullptr;
	[[nodiscard]] Status operator()(std::span<const ViewportPrimitive> primitives) const noexcept {
		return consume(state, primitives);
	}
};

/** @brief Borrow a typed callback and its payload from the current CPU request. */
struct CommonViewportInvocation {
	void* state = nullptr;
	Status (*invoke)(void*, ViewportContext&, ViewportPrimitiveSink) noexcept = nullptr;
};

/** @brief Move-only CPU callback owner for the selected renderer. */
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
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Size of the allocated callback object, excluding storage reached through its captures. */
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
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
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
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
		[[nodiscard]] std::size_t devOwnedBytes() const noexcept override { return sizeof(Model); }
#endif
		Callback callback_;
	};
	std::unique_ptr<Interface> callback_{};
};
using OwnedCommonViewportCallback = OwnedViewportCallback<CommonViewportContext>;
} // namespace detail::renderer
/** @} */
} // namespace FlowUi
