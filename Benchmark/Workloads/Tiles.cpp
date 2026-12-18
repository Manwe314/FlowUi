#include "Workloads/Tiles.hpp"

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/UserInterface/PointerInteraction.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"

namespace bench {
namespace {
using FlowUi::ErrorCode;
using FlowUi::Status;
using FlowUi::detail::render::ClipInterval;
using FlowUi::detail::render::PrimitiveKind;
using FlowUi::detail::render::RenderPrimitive;
using FlowUi::detail::render::RenderRect;

constexpr RenderRect surface{0, 0, 1280, 840};
constexpr Clay_Color background{16, 24, 32, 255};
constexpr std::uint64_t digestBasis = 14695981039346656037ull;

[[nodiscard]] constexpr Clay_Color pulse(std::uint32_t action) noexcept {
	return {static_cast<float>(240 + action % 16), static_cast<float>((action >> 4) & 255),
			static_cast<float>((action >> 12) & 255), 255};
}

[[nodiscard]] constexpr std::uint32_t rgba(const Clay_Color& color) noexcept {
	return static_cast<std::uint32_t>(color.r) | (static_cast<std::uint32_t>(color.g) << 8) |
		   (static_cast<std::uint32_t>(color.b) << 16) |
		   (static_cast<std::uint32_t>(color.a) << 24);
}

// FNV-1a on four little-endian uint16 coordinates followed by RGBA bytes.
// As in tiles.py, hash the moving tile last so only 12 bytes change per
// observation.
[[nodiscard]] constexpr std::uint64_t appendRect(std::uint64_t digest, RenderRect bounds,
												 std::uint32_t color) noexcept {
	const auto position = std::uint32_t(bounds.x) | (std::uint32_t(bounds.y) << 16);
	const auto size = std::uint32_t(bounds.width) | (std::uint32_t(bounds.height) << 16);
	for (const auto word : {position, size, color}) {
		for (unsigned shift = 0; shift < 32; shift += 8)
			digest = (digest ^ ((word >> shift) & 255u)) * 1099511628211ull;
	}
	return digest;
}

[[nodiscard]] bool matches(const auto& actual, const RenderRect& expected) noexcept {
	return actual.x == expected.x && actual.y == expected.y && actual.width == expected.width &&
		   actual.height == expected.height;
}

[[nodiscard]] bool located(Clay_ElementId id, const RenderRect& expected) noexcept {
	// Clay_GetElementData alone can still return a box from a previous, larger
	// level.
	return FlowUi::detail::manager_storage::hasPointerElement(id.id) &&
		   matches(Clay_GetElementData(id).boundingBox, expected);
}
} // namespace

Status Tiles::reject(std::string_view reason, ErrorCode code) noexcept {
	failure_ = reason;
	return FlowUi::unexpectedError(FlowUi::makeError(code, FlowUi::ErrorSite::AppFrameDispatch));
}

Status Tiles::prepare(std::uint32_t seed) noexcept try {
	retire();
	rootId_ = CLAY_ID("Bench.Grid");
	for (std::uint32_t row = 0; row < rows; ++row)
		rowIds_[row] = CLAY_IDI("Bench.Row", row);

	// Reduce before multiplying to keep the generator identical for every uint32
	// seed.
	const auto phase = seed % 192;
	items_.reserve(columns * rows);
	for (std::uint32_t index = 0; index < columns * rows; ++index) {
		const auto column = index % columns;
		const auto row = index / columns;
		const Clay_Color color{static_cast<float>(48 + (31 * column + phase) % 192),
							   static_cast<float>(48 + (13 * row + 3 * phase) % 192),
							   static_cast<float>(32 + (29 * index + 7 * phase) % 192), 255};
		const RenderRect bounds{static_cast<float>(64 + column * 18),
								static_cast<float>(36 + row * 12), 16, 10};
		items_.emplace_back(CLAY_IDI("Bench.Tile", index), color, bounds);
	}
	return {};
} catch (...) {
	failure_ = "could not prepare tile fixture";
	return FlowUi::unexpectedError(
		FlowUi::detail::currentExceptionError(FlowUi::ErrorSite::AppInitialize));
}

Status Tiles::enterLevel(std::uint32_t load) noexcept {
	load_ = constructed_ = actionIndex_ = 0;
	actualDigest_ = 0;
	failure_ = {};
	if (items_.empty())
		return reject("tile fixture not prepared", ErrorCode::ObjectNotInitialized);
	if (load == 0 || load > items_.size())
		return reject("load outside 1..4096", ErrorCode::InputRangeInvalid);
	load_ = load;
	staticDigest_ = appendRect(digestBasis, surface, rgba(background));
	for (std::uint32_t index = 1; index < load_; ++index)
		staticDigest_ = appendRect(staticDigest_, items_[index].bounds, rgba(items_[index].color));
	return {};
}

Status Tiles::build(FlowUi::UiManager& ui, std::uint32_t actionIndex) noexcept {
	if (!load_ || !Clay_GetCurrentContext())
		return reject("tiles require an active level and layout", ErrorCode::FramePhaseViolation);
	actionIndex_ = actionIndex;
	constructed_ = 0;
	actualDigest_ = 0;
	Clay_ElementDeclaration grid{};
	grid.layout.sizing = {CLAY_SIZING_FIXED(surface.width), CLAY_SIZING_FIXED(surface.height)};
	grid.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
	grid.layout.padding = {64, 64, 36, 36};
	grid.backgroundColor = background;
	Clay_ElementDeclaration row{};
	row.layout.sizing = {CLAY_SIZING_FIXED(1152), CLAY_SIZING_FIXED(12)};
	row.layout.childGap = 2;
	Clay_ElementDeclaration cell{};
	cell.layout.sizing = {CLAY_SIZING_FIXED(16), CLAY_SIZING_FIXED(10)};
	CLAY(rootId_, grid) {
		for (const auto& rowId : rowIds_) {
			CLAY(rowId, row) {
				for (std::uint32_t column = 0; column < columns && constructed_ < load_; ++column) {
					const auto& tile = items_[constructed_];
					cell.backgroundColor = constructed_ == 0 ? pulse(actionIndex) : tile.color;
					CLAY(tile.id, cell) {
						++constructed_;
					}
				}
			}
		}
	}
	return ui.frameStatus();
}

Status Tiles::observe() noexcept {
	if (!load_ || constructed_ != load_ || !Clay_GetCurrentContext())
		return reject("incomplete tile layout", ErrorCode::FramePhaseViolation);
	const auto& last = items_[load_ - 1];
	if (!located(rootId_, surface) || !located(items_[0].id, items_[0].bounds) ||
		!located(last.id, last.bounds))
		return reject("root or boundary tile geometry changed", ErrorCode::RenderCommandInvalid);
	if (load_ < items_.size() &&
		FlowUi::detail::manager_storage::hasPointerElement(items_[load_].id.id))
		return reject("first inactive tile still present", ErrorCode::RenderCommandInvalid);
	return {};
}

std::uint64_t Tiles::expectedDigest() const noexcept {
	return load_ ? appendRect(staticDigest_, items_[0].bounds, rgba(pulse(actionIndex_))) : 0;
}

#if BENCH_RECORDING
Status Tiles::verify(std::span<const RenderPrimitive> primitives,
					 std::span<const ClipInterval> clips, std::uint32_t actionIndex) noexcept {
	failure_ = {};
	actionIndex_ = actionIndex;
	actualDigest_ = 0;
	if (!load_ || primitives.size() != load_ + 1)
		return reject("incorrect recorded tile count", ErrorCode::RenderCommandInvalid);
	std::size_t covered = 0;
	for (const auto& interval : clips) {
		if (!matches(interval.clip, surface) || interval.firstPrimitive != covered ||
			!interval.primitiveCount || interval.primitiveCount > primitives.size() - covered)
			return reject("unexpected tile clip", ErrorCode::RenderCommandInvalid);
		covered += interval.primitiveCount;
	}
	if (covered != primitives.size())
		return reject("incomplete tile clip coverage", ErrorCode::RenderCommandInvalid);

	auto digest = digestBasis;
	for (std::size_t index = 0; index < primitives.size(); ++index) {
		const auto& primitive = primitives[index];
		const auto& bounds = index == 0 ? surface : items_[index - 1].bounds;
		if (primitive.kind != PrimitiveKind::Shape || primitive.border ||
			primitive.cornerRadii != std::array<float, 4>{} || !matches(primitive.bounds, bounds))
			return reject("incorrect tile shape or location", ErrorCode::RenderCommandInvalid);
		if (index != 1)
			digest = appendRect(digest, primitive.bounds, primitive.colorRgba8);
	}
	actualDigest_ = appendRect(digest, primitives[1].bounds, primitives[1].colorRgba8);
	if (primitives[1].colorRgba8 != rgba(pulse(actionIndex)))
		return reject("stale tile pulse", ErrorCode::RenderCommandInvalid);
	if (actualDigest_ != expectedDigest())
		return reject("tile or background colors changed", ErrorCode::RenderCommandInvalid);
	return {};
}
#endif

void Tiles::retire() noexcept {
	std::vector<Tile>().swap(items_);
	load_ = constructed_ = actionIndex_ = 0;
	staticDigest_ = actualDigest_ = 0;
	failure_ = {};
}

} // namespace bench
