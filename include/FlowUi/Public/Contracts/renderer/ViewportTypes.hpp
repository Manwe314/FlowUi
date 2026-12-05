#pragma once

#include "FlowUi/Public/Contracts/renderer/GraphicsTypes.hpp"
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

private:
	friend struct detail::renderer::CommonViewportAccess;
	friend class detail::renderer::CommonViewportCompiler;
	void* state_ = nullptr;
	Result<ViewportImageUse> (*image_)(void*, ResourceKey, PixelExtent, bool) noexcept = nullptr;
	Result<ViewportImageUse> (*texture_)(void*, const TextureRef&) noexcept = nullptr;
	Result<ViewportImageUse> (*viewport_)(void*, ViewportImageSource) noexcept = nullptr;
	Result<ViewportFontUse> (*font_)(void*, FontId) noexcept = nullptr;
	Result<ViewportGlyphUse> (*glyphs_)(void*, const PositionedGlyphRun&) noexcept = nullptr;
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

/** Exact, nonthrowing boundary required of owned common viewport callbacks. */
template <typename Callback>
concept CommonViewportCallbackConcept =
	requires(Callback& callback, CommonViewportContext& context) {
		{ std::invoke(callback, context) } noexcept -> std::same_as<Status>;
	};

namespace detail::renderer {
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
	[[nodiscard]] Return operator()(Context& context) noexcept {
		return callback_->invoke(context);
	}

private:
	struct Interface {
		virtual ~Interface() = default;
		[[nodiscard]] virtual Return invoke(Context&) noexcept = 0;
	};
	template <typename Callback>
	struct Model final : Interface {
		explicit Model(Callback&& callback) : callback_(std::move(callback)) {}
		explicit Model(const Callback& callback) : callback_(callback) {}
		[[nodiscard]] Return invoke(Context& context) noexcept override {
			return std::invoke(callback_, context);
		}
		Callback callback_;
	};
	std::unique_ptr<Interface> callback_{};
};
using OwnedCommonViewportCallback = OwnedViewportCallback<CommonViewportContext>;
} // namespace detail::renderer
} // namespace FlowUi
