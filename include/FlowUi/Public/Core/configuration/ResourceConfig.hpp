#pragma once

#include <filesystem>
#include <optional>
#include <vector>

namespace FlowUi {

/**
 * Resource lookup roots containing shaders/, fonts/, and optional application assets.
 * Explicit roots are searched before enabled discovery paths; paths are owned by the configuration.
 */
struct ResourceConfig {
	/** Caller-supplied roots searched in order before enabled default discovery paths. */
	std::vector<std::filesystem::path> roots;
	/** Executable-directory override for hosts/tests; empty uses automatic executable discovery. */
	std::filesystem::path executable_directory;
	/** Search platform installation and executable-relative resource locations. */
	bool use_platform_defaults = true;
	/** Search the configured build-tree resource directory when available. */
	bool use_build_directory = true;
	/** Optional absolute directory for relative application files. Overrides the executable's
	 * assets entry. No declaration retains direct file semantics. Separate from framework roots. */
	std::optional<std::filesystem::path> applicationRoot{};
};

} // namespace FlowUi
