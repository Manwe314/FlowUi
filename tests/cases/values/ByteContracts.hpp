#pragma once

#include "FlowUi/Private/Core/UserInterface/text/TextStorage.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"
#if FLOWUI_CONFIG_FSELI
#include "FSEL/internal/NumericText.hpp"
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "Schema.hpp"
#endif

#include <algorithm>
#include <array>
#include <cstdint>
#include <filesystem>

namespace FlowUi::test::values {

inline constexpr std::size_t byteLimit = 8192;

/** Check lexical resolution without opening any file supplied by the corpus. */
[[nodiscard]] inline bool confinedPath(std::string_view bytes) {
#ifdef _WIN32
	const std::filesystem::path base{"C:/suite/assets"};
#else
	const std::filesystem::path base{"/suite/assets"};
#endif
	const auto root = ResourceRoot::fromAbsolute(base);
	if (!root)
		return false;
	const auto resolved = root->resolve(bytes);
	const auto repeat = root->resolve(bytes);
	if (!resolved) {
		return !repeat && resolved.error().code == repeat.error().code &&
			   resolved.error().site == ErrorSite::ResourceLocate &&
			   resolved.error().code ==
				   (bytes.empty() ? ErrorCode::AssetPathEmpty : ErrorCode::AssetPathInvalid);
	}
	if (!repeat || *repeat != *resolved || bytes.find('\0') != bytes.npos)
		return false;
	const auto relative = resolved->lexically_relative(base);
	return !relative.empty() && !relative.is_absolute() &&
		   std::ranges::find(relative, std::filesystem::path("..")) == relative.end();
}

/** Check byte preservation and bounded cursor movement, including malformed input. */
[[nodiscard]] inline bool textBoundaries(std::string_view bytes) {
	namespace text = detail::text;
	const auto storage = text::makeFieldStorage(TextFieldMode::MultiLine, bytes);
	if (text::copy(storage) != bytes ||
		text::lineCount(storage) != 1u + static_cast<std::size_t>(std::ranges::count(bytes, '\n')))
		return false;
	const std::array offsets{std::size_t{0}, bytes.size() / 2, bytes.size(),
							 text::MultiLineStorage::TargetChunkBytes};
	for (const auto offset : offsets) {
		const auto position = text::clampUtf8Boundary(storage, offset);
		if (position > std::min(bytes.size(), offset) ||
			text::previousUtf8Codepoint(storage, position) > position)
			return false;
		const auto next = text::nextUtf8Codepoint(storage, position);
		if (next > bytes.size() || next < position || (next == position && position < bytes.size()))
			return false;
	}
	return true;
}

#if FLOWUI_CONFIG_FSELI
/** Complete integer inputs must survive canonical decimal formatting exactly. */
template <typename Integer>
[[nodiscard]] bool numericRoundTrip(std::string_view bytes) {
	using namespace FSEL::detail::numeric_text;
	const auto parsed = parse<Integer>(bytes);
	if (parsed.status != ParseStatus::Complete)
		return parse<Integer>(bytes).status == parsed.status;
	const auto formatted = format(parsed.value);
	const auto roundTrip = parse<Integer>(formatted.view());
	return roundTrip.status == ParseStatus::Complete && roundTrip.value == parsed.value;
}
#endif


/** Share the exact bounded properties between deterministic replay and libFuzzer. */
[[nodiscard]] inline bool verifyBytes(std::string_view bytes) {
	if (bytes.size() > byteLimit || !confinedPath(bytes) || !textBoundaries(bytes))
		return false;
#if FLOWUI_CONFIG_FSELI
	if (!numericRoundTrip<std::int64_t>(bytes) || !numericRoundTrip<std::uint64_t>(bytes))
		return false;
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	if (!schemaRoundTrip(bytes))
		return false;
#endif
	return true;
}
} // namespace FlowUi::test::values
