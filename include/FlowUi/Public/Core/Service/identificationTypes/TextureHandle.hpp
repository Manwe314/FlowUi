#pragma once

#include <compare>
#include <cstdint>

namespace FlowUi {

/** @brief App-level, generation-checked identity for a UI texture resource. */
struct TextureHandle {
	/** Opaque resource slot; zero is invalid. */
	uint32_t index = 0;
	/** Slot generation guarding against reuse; zero is invalid. */
	uint32_t generation = 0;

	/**
	 * @brief Return whether both fields are nonzero; the owning manager validates liveness.
	 * @see packed() for an example of encoding and comparing handles.
	 */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return index != 0 && generation != 0;
	}

	/**
	 * @brief Encode generation in the high 32 bits and index in the low 32 bits.
	 * @par Example
	 * @code{.cpp}
	 * const std::uint64_t packed = texture.handle.packed();
	 * const auto restored = FlowUi::TextureHandle::fromPacked(packed);
	 * const bool same = texture.handle == restored;
	 * const auto ordering = texture.handle <=> restored;
	 * @endcode
	 */
	[[nodiscard]] constexpr uint64_t packed() const noexcept {
		return (static_cast<uint64_t>(generation) << 32u) | index;
	}

	/**
	 * @brief Decode packed fields without validating resource liveness or ownership.
	 * @see packed() for an example of encoding and comparing handles.
	 */
	[[nodiscard]] static constexpr TextureHandle fromPacked(uint64_t value) noexcept {
		return TextureHandle{
			.index = static_cast<uint32_t>(value),
			.generation = static_cast<uint32_t>(value >> 32u),
		};
	}

	/**
	 * Compare slot index and generation lexicographically.
	 * @see packed() for an example of encoding and comparing handles.
	 */
	[[nodiscard]] auto operator<=>(const TextureHandle&) const noexcept = default;
};

/** Sentinel for an absent texture resource. */
inline constexpr TextureHandle InvalidTextureHandle{};

} // namespace FlowUi
