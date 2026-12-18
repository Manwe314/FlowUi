#pragma once

/** @file
 * @brief Public AgenticVerification declarations for optional development services.
 */
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW

#include "devSystems/devAgenticWorkflow/AgenticJson.hpp"

namespace FlowUi::devSystems::agentic {

/** @brief Validate a finite suite and resolve all defaults without acquiring runtime control. */
[[nodiscard]] Result<Json> normalize_verification_request(const Json& request) noexcept;
/** @brief Hash normalized execution identity, excluding retry identity and response preferences. */
[[nodiscard]] std::string verification_request_digest(const Json& normalized_request);
/** @brief Page case details with a cursor bound to immutable report identity and a hard byte bound. */
[[nodiscard]] Result<Json> verification_report_page(const Json& report, const Json& arguments,
													std::string_view detail = "all") noexcept;
/** @brief Count required assertions and checkpoints independently of command transport success. */
[[nodiscard]] Json verification_assertion_coverage(const Json& case_reports);
/** @brief A definite mismatch fails; incomplete required observations or cleanup are inconclusive. */
[[nodiscard]] std::string_view verification_report_verdict(const Json& coverage,
														   bool execution_complete,
														   bool cleanup_complete) noexcept;

} // namespace FlowUi::devSystems::agentic

#endif
