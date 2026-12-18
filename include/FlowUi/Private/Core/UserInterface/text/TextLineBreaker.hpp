#pragma once

#include <string_view>
#include <vector>

#include "FlowUi/Private/Contracts/textLayout/TextLayoutRecords.hpp"
#include "FlowUi/Public/Core/UserInterface/inputFields/InputFieldTypes.hpp"

namespace FlowUi::detail::text {

/* Greedy LTR wrapping over layout-record cluster boundaries. */
[[nodiscard]] std::vector<TextRange> breakVisualLines(
	std::string_view text,
	const TextLayoutResult& layout,
	float maximumWidth);

} // namespace FlowUi::detail::text
