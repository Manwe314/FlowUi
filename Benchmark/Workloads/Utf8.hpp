#pragma once
#include "FlowUi/Private/Core/UserInterface/text/TextAnalysis.hpp"
#include <array>
#include <string_view>

namespace bench::utf8 {
using FlowUi::detail::text::DecodedCodepoint;
using FlowUi::detail::text::decodeNextUtf8;
constexpr std::array loads{16u, 64u, 256u, 1024u, 4096u, 16384u};
constexpr unsigned blockBytes = 16;
constexpr unsigned phases = 16;
constexpr std::uint64_t initialDigest = 14695981039346656037ull;

struct Pattern {
	std::string_view name;
	std::string_view bytes;
	std::u32string_view scalars;
};
constexpr Pattern patterns[]{
	{"ascii", "ABCDEFGHIJKLMNOP", U"ABCDEFGHIJKLMNOP"},
	{"multibyte", "ABCDEFG\xC2\xA2\xE2\x82\xAC\xF0\x9F\x8C\x8D", U"ABCDEFG\u00A2\u20AC\U0001F30D"}};
static_assert(patterns[0].bytes.size() == blockBytes && patterns[1].bytes.size() == blockBytes);

// The largest offset is 16384. Both byte boundaries and the Unicode scalar
// fit in one word, so the digest catches a skipped or mis-sized character.
[[nodiscard]] constexpr std::uint64_t append(std::uint64_t digest,
											 const DecodedCodepoint& scalar) noexcept {
	const auto packed = scalar.value | (std::uint64_t{scalar.startByte} << 21) |
						(std::uint64_t{scalar.endByte} << 37);
	return (digest ^ packed) * 1099511628211ull;
}

[[nodiscard]] inline bool decode(std::string_view bytes, std::uint64_t& digest) noexcept {
	std::size_t offset = 0;
	digest = initialDigest;
	while (offset < bytes.size()) {
		DecodedCodepoint scalar;
		const auto start = offset;
		if (!decodeNextUtf8(bytes, offset, scalar) || offset <= start)
			return false;
		digest = append(digest, scalar);
	}
	return offset == bytes.size();
}

// Build the reference independently from the known UTF-32 pattern.
[[nodiscard]] inline std::uint64_t reference(const Pattern& pattern, unsigned phase,
											 unsigned load) noexcept {
	std::uint64_t digest = initialDigest;
	std::size_t offset = 0;
	for (unsigned block = 0; block < load / blockBytes; ++block) {
		for (auto scalar : pattern.scalars) {
			if (scalar == U'A')
				scalar += (phase + block) % phases;
			const auto width = scalar < 0x80	  ? 1u
							   : scalar < 0x800	  ? 2u
							   : scalar < 0x10000 ? 3u
												  : 4u;
			digest = append(digest, {scalar, offset, offset + width});
			offset += width;
		}
	}
	return digest;
}

} // namespace bench::utf8
