#pragma once

#include "devSystems/devAgenticWorkflow/AgenticInteraction.hpp"

namespace FlowUi::test::values {
/** Independently parsed copies of a plan must produce the same semantic identity. */
[[nodiscard]] inline bool schemaRoundTrip(std::string_view bytes) {
	using namespace devSystems::agentic;
	const auto parsed = parse_json(bytes, 8192);
	if (!parsed)
		return !parse_json(bytes, 8192);
	const auto canonical = write_json(*parsed);
	const auto copy = parse_json(canonical);
	if (!copy || write_json(*copy) != canonical)
		return false;
	const auto first = interaction_plan_from_json(*parsed);
	const auto second = interaction_plan_from_json(*copy);
	if (!first || !second)
		return !first && !second && first.error().code == second.error().code;
	const auto digest = interaction_plan_digest(*first);
	const auto repeated = interaction_plan_digest(*second);
	return digest && repeated && *digest == *repeated;
}
} // namespace FlowUi::test::values
