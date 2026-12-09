#pragma once
#include "DeterministicTextLayoutProvider.hpp"
#include <atomic>
namespace FlowUi::test {
[[nodiscard]] uint32_t registeredTextSourceSignature() noexcept;
/** Real source-registered replacement; the independently built function participates in each
 * operation. */
class RegisteredTextProvider : public DeterministicTextLayoutProvider {
public:
	inline static std::atomic_uint64_t fractionalViewportRequests{0};

	[[nodiscard]] Result<detail::text::TextLayoutResult>
	layout(const detail::text::TextProviderInput& input, const Font::FontFaceData& face) noexcept {
		if (registeredTextSourceSignature() != 0xF103u)
			return unexpectedError(makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::FontParse));
		if (input.text == "Typed viewport AV" && input.fontSize == 1 &&
			input.pointsToPixelsScale == 12.5f && input.letterSpacing == 0.375f &&
			input.includeGlyphGeometry) {
			fractionalViewportRequests.fetch_add(1, std::memory_order_relaxed);
		}
		return DeterministicTextLayoutProvider::layout(input, face);
	}
};
} // namespace FlowUi::test
