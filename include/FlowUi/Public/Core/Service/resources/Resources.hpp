#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/ResourceConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include <filesystem>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace FlowUi {

/** @brief An owned, absolute base for lexical path composition. Copyable independently of a run.
 * Neither construction nor resolution accesses the filesystem or confines symlinks. */
class ResourceRoot final {
public:
	/** @brief Create a base from a native absolute path, even if the directory does not exist yet.
	 * An empty path returns AssetPathEmpty. Relative or NUL-containing paths return
	 * AssetPathInvalid. */
	[[nodiscard]] static Result<ResourceRoot>
	fromAbsolute(const std::filesystem::path& directory) noexcept;

	/** @brief Join a relative UTF-8 name, interpreting both slash styles as separators.
	 * Empty input returns AssetPathEmpty. Invalid UTF-8, NUL, rooted names, drive prefixes
	 * and traversal above the base return AssetPathInvalid. The result owns its storage. */
	[[nodiscard]] Result<std::filesystem::path>
	resolve(std::string_view relativeName) const noexcept;

private:
	explicit ResourceRoot(std::filesystem::path directory) noexcept
		: directory_(std::move(directory)) {}
	std::filesystem::path directory_;
};

/**
 * @brief Convert UTF-8 text to a native filesystem path without a Windows code-page conversion.
 * @param text UTF-8 path bytes; copied into the returned path.
 * @return Owned native path. This conversion does not check existence or resolve resources.
 * Encoding and allocation failures are returned as FlowUi errors.
 * @par Example
 * @code{.cpp}
 * std::string_view utf8 = "assets/logo.png";
 * auto result = FlowUi::path_from_utf8(utf8);
 * if (!result)
 *     throw FlowUi::FlowUiException(result.error());
 * std::filesystem::path path = std::move(*result);
 * @endcode
 */
[[nodiscard]] Result<std::filesystem::path> path_from_utf8(std::string_view text) noexcept;
/**
 * @brief Serialize a native filesystem path as UTF-8 using generic path separators.
 * @param path Native path to encode; no file access is performed.
 * @return Owned UTF-8 string.
 * Encoding and allocation failures are returned as FlowUi errors.
 * @par Example
 * @code{.cpp}
 * std::filesystem::path path{"assets/logo.png"};
 * auto result = FlowUi::path_to_utf8(path);
 * if (!result)
 *     throw FlowUi::FlowUiException(result.error());
 * std::string utf8 = std::move(*result);
 * @endcode
 */
[[nodiscard]] Result<std::string> path_to_utf8(const std::filesystem::path& path) noexcept;
/**
 * @brief Locate a packaged resource in configured search order.
 * @param name Relative resource name confined to its root, or an absolute path override.
 * @param config Explicit roots and opt-in/out controls for fallback discovery.
 * @return Located native path, or a structured discovery/path-validation error.
 * Explicit roots come first. Native discovery can then search environment,
 * platform and build defaults. In a browser, platform defaults append /flowui
 * in the virtual filesystem. Executable and build directory settings are ignored.
 * The returned path owns its storage. This call does not cache resource contents.
 * @par Example
 * @code{.cpp}
 * FlowUi::ResourceConfig configuration{};
 * configuration.roots.emplace_back("assets");
 * configuration.use_platform_defaults = false;
 * configuration.use_build_directory = false;
 *
 * auto result = FlowUi::locate_resource("logo.png", configuration);
 * if (!result)
 *     throw FlowUi::FlowUiException(result.error());
 * std::filesystem::path path = std::move(*result);
 * @endcode
 */
[[nodiscard]] Result<std::filesystem::path> locate_resource(const std::filesystem::path& name,
															const ResourceConfig& config = {}) noexcept;
/**
 * @brief Read an entire file as bytes through a native filesystem path.
 * @param path File to open directly, without resource-root discovery.
 * @return Owned bytes, including an empty vector for an empty file, or
 * AssetOpenFailed/AssetReadFailed when the file cannot be opened or fully read.
 * Allocation failures are returned as AllocationFailed.
 * @par Example
 * @code{.cpp}
 * std::filesystem::path path{"assets/logo.png"};
 * auto result = FlowUi::read_file_bytes(path);
 * if (!result)
 *     throw FlowUi::FlowUiException(result.error());
 * std::vector<unsigned char> bytes = std::move(*result);
 * @endcode
 */
[[nodiscard]] Result<std::vector<unsigned char>> read_file_bytes(const std::filesystem::path& path) noexcept;

} // namespace FlowUi
