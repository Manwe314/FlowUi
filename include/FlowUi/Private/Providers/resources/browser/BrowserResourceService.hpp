#pragma once

#include "FlowUi/Private/Contracts/resources/ResourceServiceConcept.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

namespace FlowUi::detail {

/** Search the virtual filesystem populated by Emscripten before main runs. */
class BrowserResourceService final {
public:
	static constexpr std::uint32_t contractRevision = 1u;
	static constexpr bool mayDeferPreparation = false;

	/** Preserve explicit roots ahead of the framework files bundled with the page. */
	[[nodiscard]] static Result<ResourceConfig>
	frameworkConfig(const ResourceConfig& config) noexcept try {
		ResourceConfig effective{.roots = config.roots,
								 .use_platform_defaults = false,
								 .use_build_directory = false,
								 .applicationRoot = config.applicationRoot};
		if (config.use_platform_defaults) {
			effective.roots.emplace_back("/flowui");
			if (!effective.applicationRoot && std::filesystem::is_directory("/assets"))
				effective.applicationRoot.emplace("/assets");
		}
		return effective;
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::ResourceLocate));
	}

	/** Resolve the preloaded framework and any separately declared application directory. */
	[[nodiscard]] Status prepare(const ResourceConfig& config, ResourceLayout& layout) noexcept
		try {
		if (prepared_)
			return unexpectedError(
				makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::ResourceLocate));
		auto framework = frameworkConfig(config);
		if (!framework)
			return unexpectedError(framework.error());
		for (auto& directory : framework->roots) {
			if (directory.is_relative())
				directory = directory.empty() ? std::filesystem::current_path()
											  : std::filesystem::absolute(directory);
		}
		ResourceLayout candidate;
		if (framework->applicationRoot) {
			auto root = ResourceRoot::fromAbsolute(*framework->applicationRoot);
			if (!root)
				return unexpectedError(root.error());
			auto directory = root->resolve(".");
			if (!directory)
				return unexpectedError(directory.error());
			if (!std::filesystem::is_directory(*directory))
				return unexpectedError(
					makeError(ErrorCode::AssetNotFound, ErrorSite::ResourceLocate));
			framework->applicationRoot = std::move(*directory);
			candidate.application.emplace(std::move(*root));
		}
		candidate.framework = std::move(*framework);
		layout = std::move(candidate);
		prepared_ = true;
		return {};
	} catch (const std::filesystem::filesystem_error&) {
		return unexpectedError(makeError(ErrorCode::AssetOpenFailed, ErrorSite::ResourceLocate));
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::ResourceLocate));
	}

	/** Release the run without unmounting files owned by the page. */
	void shutdown() noexcept { prepared_ = false; }

private:
	bool prepared_ = false;
};

} // namespace FlowUi::detail
