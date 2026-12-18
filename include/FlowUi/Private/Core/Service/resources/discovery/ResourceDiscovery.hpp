#pragma once

#include <filesystem>

#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"

namespace FlowUi::detail {

[[nodiscard]] bool validResourceText(std::string_view text) noexcept;

/** Join a manager input once. Direct absolute paths and legacy calls bypass the root. */
[[nodiscard]] Result<std::filesystem::path>
resolveApplicationFile(const ResourceRoot* root, const std::filesystem::path& path) noexcept;

/* Resolve a packaged resource using the application's existing lookup policy. */
[[nodiscard]] Result<std::filesystem::path> locate_resource(const std::filesystem::path& name,
															const ResourceConfig& config);

} // namespace FlowUi::detail
