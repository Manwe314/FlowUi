#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include "devSystems/devMonitoringAndReporting/reporting/DevDiagnosticsReporting.hpp"
#include <filesystem>

namespace FlowUi::devSystems {

/** @brief View definitions accompanying the exact owned evidence set. */
struct DevDiagnosticsExportMetadata {
	/** Owned human-readable description of the exported investigation filter. */
	std::string filter_description{};
	/** Exact diagnostic grouping key represented by the export. */
	DevErrorGroupKey group_key{};
	/** Grouping rule represented by group_key. */
	DevErrorGroupMode group_mode = DevErrorGroupMode::Contract;
	/** Whether the exported dataset is a frozen investigation. */
	bool frozen = false;
};

/**
 * @brief Serialize diagnostic evidence and view metadata as versioned JSON.
 * @return An owned string with exact decimal integer values, or a serialization error.
 */
[[nodiscard]] Result<std::string>
serialize_diagnostics_json(const DevDiagnosticsInvestigation& investigation,
						   const DevDiagnosticsExportMetadata& metadata = {}) noexcept;

/**
 * @brief Format diagnostic advice and history with a complete JSON evidence appendix.
 * @return Owned Markdown text or a serialization error.
 */
[[nodiscard]] Result<std::string>
serialize_diagnostics_markdown(const DevDiagnosticsInvestigation& investigation,
							   const DevDiagnosticsExportMetadata& metadata = {}) noexcept;

/**
 * @brief Write the investigation to `path_prefix.json` and `path_prefix.md`.
 *
 * Call outside drawing callbacks with a nonempty prefix and at least one occurrence. Existing
 * output or temporary files cause failure.
 * @return Success only after publishing both files.
 */
[[nodiscard]] Status
write_diagnostics_export(const DevDiagnosticsInvestigation& investigation,
						 const std::filesystem::path& path_prefix,
						 const DevDiagnosticsExportMetadata& metadata = {}) noexcept;

} // namespace FlowUi::devSystems

#endif
