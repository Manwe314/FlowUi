#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"

#include <array>
#include <clay.h>
#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace FlowUi {
class UiManager;
}

namespace bench {

/** layout.tiles@1 declares a fixed grid with a variable prefix of opaque
 * rectangles. */
class Tiles final {
public:
	/** Reserve and generate every indexed item before starting the application.
	 */
	[[nodiscard]] FlowUi::Status prepare(std::uint32_t seed) noexcept;
	/** Activate a prefix and compute its static reference digest outside
	 * measurement. */
	[[nodiscard]] FlowUi::Status enterLevel(std::uint32_t load) noexcept;
	/** Declare the fixed root, all rows and only the active tiles in the current
	 * layout. */
	[[nodiscard]] FlowUi::Status build(FlowUi::UiManager& ui, std::uint32_t actionIndex) noexcept;
	/** Check the current layout's IDs and boundary cells in constant time after
	 * layout. */
	[[nodiscard]] FlowUi::Status observe() noexcept;
#if BENCH_RECORDING
	/** Validate an entire retained submission after timing, including its action
	 * marker. */
	[[nodiscard]] FlowUi::Status
	verify(std::span<const FlowUi::detail::render::RenderPrimitive> primitives,
		   std::span<const FlowUi::detail::render::ClipInterval> clips,
		   std::uint32_t actionIndex) noexcept;
	/** Validate the submission corresponding to the most recent build. */
	[[nodiscard]] FlowUi::Status
	verify(std::span<const FlowUi::detail::render::RenderPrimitive> primitives,
		   std::span<const FlowUi::detail::render::ClipInterval> clips) noexcept {
		return verify(primitives, clips, actionIndex_);
	}
#endif
	/** Number of tile declarations actually executed in the last build. */
	[[nodiscard]] std::uint32_t constructed() const noexcept { return constructed_; }
	/** Reference digest for the most recently built or verified action. */
	[[nodiscard]] std::uint64_t expectedDigest() const noexcept;
	/** Observed digest of the most recently validated recording, zero without
	 * evidence. */
	[[nodiscard]] std::uint64_t actualDigest() const noexcept { return actualDigest_; }
	/** Reason for the most recent failed workload check. */
	[[nodiscard]] std::string_view failure() const noexcept { return failure_; }
	/** Release the fixture only after the runtime has retired. */
	void retire() noexcept;

private:
	static constexpr std::uint32_t columns = 64;
	static constexpr std::uint32_t rows = 64;
	struct Tile {
		Clay_ElementId id;
		Clay_Color color;
		FlowUi::detail::render::RenderRect bounds;
	};

	[[nodiscard]] FlowUi::Status reject(std::string_view reason, FlowUi::ErrorCode code) noexcept;

	std::array<Clay_ElementId, rows> rowIds_{};
	Clay_ElementId rootId_{};
	std::vector<Tile> items_;
	std::string_view failure_;
	std::uint64_t staticDigest_ = 0;
	std::uint64_t actualDigest_ = 0;
	std::uint32_t load_ = 0;
	std::uint32_t constructed_ = 0;
	std::uint32_t actionIndex_ = 0;
};

} // namespace bench
