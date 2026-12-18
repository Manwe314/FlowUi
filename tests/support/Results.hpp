#pragma once

#include "Checks.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include <utility>

namespace FlowUi::test {
/** Check contractual error identity including the data attributed to the subject. */
[[nodiscard]] inline bool
sameError(const FlowUiError& actual, const FlowUiError& expected,
		  std::source_location location = std::source_location::current()) noexcept {
	const bool code = expect(actual.code == expected.code, "error.code", location);
	const bool site = expect(actual.site == expected.site, "error.site", location);
	const bool kind =
		expect(actual.subjectKind() == expected.subjectKind(), "error.kind", location);
	const bool subject = expect(actual.subject == expected.subject, "error.subject", location);
	const bool auxiliary =
		expect(actual.auxiliary == expected.auxiliary, "error.auxiliary", location);
	return code && site && kind && subject && auxiliary;
}

/** Move a verified result into the fixture, preserving the caller's location. */
template <typename Value>
[[nodiscard]] Value requireValue(Result<Value> result,
								 std::source_location location = std::source_location::current()) {
	if (!result)
		requireCheck(false, result.error().message(), location);
	return std::move(*result);
}
} // namespace FlowUi::test
