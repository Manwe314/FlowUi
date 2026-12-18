#pragma once

#include <filesystem>
#include <optional>
#include <vector>

namespace FlowUi {

/** @addtogroup flowui_config
 * @{
 */

/**
 * @brief Owned paths for framework resources and a separate application asset root.
 *
 * Native discovery can use the executable's deployment record. With platform
 * defaults enabled the browser instead searches the virtual /flowui directory
 * after explicit roots and adopts /assets if present and applicationRoot is unset.
 * The browser ignores executable_directory and use_build_directory.
 */
struct ResourceConfig {
	/** Caller-supplied roots searched in order before enabled default discovery paths. */
	std::vector<std::filesystem::path> roots;
	/** Native executable directory override. An empty path requests automatic discovery. */
	std::filesystem::path executable_directory;
	/** Enable platform discovery, including the browser virtual roots. */
	bool use_platform_defaults = true;
	/** Search the native build-tree resource directory when available. */
	bool use_build_directory = true;
	/** Absolute base for relative application files, overriding discovered asset roots.
	 * Without an explicit or discovered base, relative paths retain direct file semantics. */
	std::optional<std::filesystem::path> applicationRoot{};
};

/** @} */

} // namespace FlowUi
