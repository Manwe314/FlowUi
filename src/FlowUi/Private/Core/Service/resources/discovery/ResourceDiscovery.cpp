#include "FlowUi/Private/Core/Service/resources/discovery/ResourceDiscovery.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/resources/ResourceServiceSelection.hpp"

namespace FlowUi {
namespace fs = std::filesystem;

// Native POSIX paths are byte sequences. Portable names and deployment records require UTF-8.
bool detail::validResourceText(std::string_view text) noexcept {
	while (!text.empty()) {
		const auto lead = static_cast<unsigned char>(text.front());
		text.remove_prefix(1);
		if (!lead)
			return false;
		if (lead < 0x80)
			continue;
		if (lead < 0xc2 || lead > 0xf4)
			return false;
		const std::size_t count = lead < 0xe0 ? 1 : lead < 0xf0 ? 2 : 3;
		if (text.size() < count)
			return false;
		const auto second = static_cast<unsigned char>(text.front());
		if ((lead == 0xe0 && second < 0xa0) || (lead == 0xed && second >= 0xa0) ||
			(lead == 0xf0 && second < 0x90) || (lead == 0xf4 && second >= 0x90))
			return false;
		for (const unsigned char byte : text.substr(0, count))
			if ((byte & 0xc0) != 0x80)
				return false;
		text.remove_prefix(count);
	}
	return true;
}

Result<ResourceRoot> ResourceRoot::fromAbsolute(const fs::path& directory) noexcept try {
	if (directory.empty())
		return unexpectedError(makeError(ErrorCode::AssetPathEmpty, ErrorSite::ResourceLocate));
	if (!directory.is_absolute() ||
		directory.native().find(fs::path::value_type{}) != fs::path::string_type::npos)
		return unexpectedError(makeError(ErrorCode::AssetPathInvalid, ErrorSite::ResourceLocate));
	auto normalized = directory.lexically_normal();
	if (!normalized.has_filename() && normalized.has_relative_path())
		normalized = normalized.parent_path();
	return ResourceRoot(std::move(normalized));
} catch (const fs::filesystem_error&) {
	return unexpectedError(makeError(ErrorCode::AssetPathInvalid, ErrorSite::ResourceLocate));
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ResourceLocate));
}

Result<fs::path> ResourceRoot::resolve(std::string_view relativeName) const noexcept try {
	if (relativeName.empty())
		return unexpectedError(makeError(ErrorCode::AssetPathEmpty, ErrorSite::ResourceLocate));
	const auto invalid = makeError(ErrorCode::AssetPathInvalid, ErrorSite::ResourceLocate);
	if (directory_.empty() || relativeName.find_first_of("/\\") == 0 ||
		!detail::validResourceText(relativeName))
		return unexpectedError(invalid);

	std::string joined;
	joined.reserve(relativeName.size());
	while (!relativeName.empty()) {
		const auto end = relativeName.find_first_of("/\\");
		const auto component = relativeName.substr(0, end);
		relativeName.remove_prefix(end == std::string_view::npos ? component.size() : end + 1);
		if (component.empty() || component == ".")
			continue;
		if (component == "..") {
			if (joined.empty())
				return unexpectedError(invalid);
			const auto slash = joined.rfind('/');
			joined.resize(slash == std::string::npos ? 0 : slash);
			continue;
		}
		const char first = component.front();
		if (component.size() >= 2 && component[1] == ':' &&
			((first >= 'A' && first <= 'Z') || (first >= 'a' && first <= 'z')))
			return unexpectedError(invalid);
		if (!joined.empty())
			joined.push_back('/');
		joined.append(component);
	}
	if (joined.empty())
		return directory_;
	const auto suffix = path_from_utf8(joined);
	if (!suffix)
		return unexpectedError(suffix.error());
	return directory_ / *suffix;
} catch (const fs::filesystem_error&) {
	return unexpectedError(makeError(ErrorCode::AssetPathInvalid, ErrorSite::ResourceLocate));
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::ResourceLocate));
}

Result<fs::path> detail::resolveApplicationFile(const ResourceRoot* root,
												const fs::path& path) noexcept try {
	if (path.native().find(fs::path::value_type{}) != fs::path::string_type::npos)
		return unexpectedError(makeError(ErrorCode::AssetPathInvalid, ErrorSite::ResourceLocate));
	if (!root || path.is_absolute())
		return path;
	auto relative = path_to_utf8(path);
	if (!relative)
		return unexpectedError(relative.error());
	return root->resolve(*relative);
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ResourceLocate));
}

Result<fs::path> detail::locate_resource(const fs::path& name, const ResourceConfig& config) {
	std::error_code error;
	if (name.empty())
		return unexpectedError(makeError(ErrorCode::AssetPathEmpty, ErrorSite::ResourceLocate));
	if (name.native().find(fs::path::value_type{}) != fs::path::string_type::npos)
		return unexpectedError(makeError(ErrorCode::AssetPathInvalid, ErrorSite::ResourceLocate));
	if (name.is_absolute()) {
		if (fs::is_regular_file(name, error))
			return name;
		return unexpectedError(makeError(ErrorCode::AssetNotFound, ErrorSite::ResourceLocate));
	}
	if (name.has_root_name() || name.has_root_directory())
		return unexpectedError(makeError(ErrorCode::AssetPathEmpty, ErrorSite::ResourceLocate));
	const auto relative = name.lexically_normal();
	for (const auto& part : relative)
		if (part == "..")
			return unexpectedError(makeError(ErrorCode::AssetPathEmpty, ErrorSite::ResourceLocate));

	const auto search = [&](const ResourceConfig& effective) -> Result<fs::path> {
		for (const auto& root : effective.roots) {
			auto candidate = root / relative;
			if (fs::is_regular_file(candidate, error))
				return candidate;
		}
		return unexpectedError(makeError(ErrorCode::AssetNotFound, ErrorSite::ResourceLocate));
	};
	if (!config.use_platform_defaults && !config.use_build_directory)
		return search(config);
	auto discovered = ActiveResourceService::frameworkConfig(config);
	if (!discovered)
		return unexpectedError(discovered.error());
	return search(*discovered);
}

} // namespace FlowUi
