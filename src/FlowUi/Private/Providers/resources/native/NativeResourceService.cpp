#include "FlowUi/Private/Providers/resources/native/NativeResourceService.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/resources/discovery/ExecutableDirectory.hpp"
#include "FlowUi/Private/Core/Service/resources/discovery/ResourceDiscovery.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"
#include <cstdlib>
#include <fstream>

#if defined(_WIN32)
#define NOMINMAX
#include <io.h>
#include <windows.h>
#elif defined(__APPLE__)
#include <dlfcn.h>
#include <mach-o/dyld.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

namespace FlowUi {
namespace {

std::filesystem::path executablePath() {
#if defined(_WIN32)
	std::vector<wchar_t> buffer(512u);
	for (;;) {
		const DWORD length =
			GetModuleFileNameW(nullptr, buffer.data(), static_cast<DWORD>(buffer.size()));
		if (!length)
			return {};
		if (length < buffer.size())
			return std::filesystem::path(std::wstring(buffer.data(), length));
		buffer.resize(buffer.size() * 2u);
	}
#elif defined(__APPLE__)
	uint32_t size = 0;
	_NSGetExecutablePath(nullptr, &size);
	std::vector<char> buffer(size);
	if (_NSGetExecutablePath(buffer.data(), &size) != 0)
		return {};
	return std::filesystem::weakly_canonical(buffer.data());
#else
	std::vector<char> buffer(512u);
	for (;;) {
		const auto length = readlink("/proc/self/exe", buffer.data(), buffer.size());
		if (length < 0)
			return {};
		if (static_cast<size_t>(length) < buffer.size())
			return std::filesystem::path(std::string(buffer.data(), length));
		buffer.resize(buffer.size() * 2u);
	}
#endif
}

std::filesystem::path module_directory() {
#if defined(_WIN32)
	HMODULE module{};
	if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
								GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
							reinterpret_cast<LPCWSTR>(&module_directory), &module))
		return {};
	std::vector<wchar_t> buffer(512u);
	for (;;) {
		const DWORD length =
			GetModuleFileNameW(module, buffer.data(), static_cast<DWORD>(buffer.size()));
		if (!length)
			return {};
		if (length < buffer.size())
			return std::filesystem::path(std::wstring(buffer.data(), length)).parent_path();
		buffer.resize(buffer.size() * 2u);
	}
#else
	Dl_info info{};
	if (dladdr(reinterpret_cast<void*>(&module_directory), &info) && info.dli_fname)
		return std::filesystem::absolute(info.dli_fname).parent_path();
	return {};
#endif
}

void append_roots(std::vector<std::filesystem::path>& roots, std::filesystem::path directory) {
	// Ancestors cover bin/, multi-config output, and conventional lib/<triplet>/ layouts.
	for (unsigned level = 0u; level < 4u && !directory.empty(); ++level) {
		roots.emplace_back(directory / FLOWUI_RESOURCE_SUBDIRECTORY);
		roots.emplace_back(directory / "share" / FLOWUI_RESOURCE_SUBDIRECTORY);
#if defined(__APPLE__)
		roots.emplace_back(directory / "Resources" / FLOWUI_RESOURCE_SUBDIRECTORY);
#endif
		const auto parent = directory.parent_path();
		if (parent == directory)
			break;
		directory = parent;
	}
}

namespace fs = std::filesystem;
using detail::ResourceLayout;

// ResourceLocate subjects distinguish the failed declaration without retaining path storage.
enum class Origin : std::uint64_t { Record = 1, Framework, Application };

[[nodiscard]] FlowUiError locationError(ErrorCode code, Origin origin) noexcept {
	return makeError(code, ErrorSite::ResourceLocate, static_cast<std::uint64_t>(origin));
}

[[nodiscard]] Status checkDirectory(const fs::path& directory, Origin origin) {
	std::error_code error;
	const auto state = fs::status(directory, error);
	if (state.type() == fs::file_type::not_found)
		return unexpectedError(locationError(ErrorCode::AssetNotFound, origin));
	if (error || !fs::is_directory(state))
		return unexpectedError(locationError(ErrorCode::AssetOpenFailed, origin));
#if defined(_WIN32)
	if (_waccess(directory.c_str(), 4) != 0)
#else
	if (::access(directory.c_str(), R_OK | X_OK) != 0)
#endif
		return unexpectedError(locationError(ErrorCode::AssetOpenFailed, origin));
	return {};
}

struct Mapping {
	fs::path framework;
	std::optional<fs::path> application;
};

[[nodiscard]] Result<Mapping> readMapping(const fs::path& file) {
	const auto malformed = locationError(ErrorCode::AssetPayloadInvalid, Origin::Record);
	const auto unavailable = locationError(ErrorCode::AssetOpenFailed, Origin::Record);
	std::error_code error;
	const auto status = fs::symlink_status(file, error);
	if (status.type() == fs::file_type::not_found)
		return Mapping{};
	if (error || !fs::is_regular_file(file, error))
		return unexpectedError(unavailable);

	constexpr std::uintmax_t maximumSize = 64 * 1024;
	const auto size = fs::file_size(file, error);
	if (error)
		return unexpectedError(unavailable);
	if (size == 0 || size > maximumSize)
		return unexpectedError(malformed);
	std::ifstream stream(file, std::ios::binary);
	std::string contents(static_cast<std::size_t>(size), '\0');
	if (!stream.read(contents.data(), static_cast<std::streamsize>(size)) ||
		stream.peek() != std::char_traits<char>::eof() || stream.bad())
		return unexpectedError(unavailable);
	if (!detail::validResourceText(contents))
		return unexpectedError(malformed);

	Mapping result;
	std::string_view remaining(contents);
	while (!remaining.empty()) {
		const auto end = remaining.find('\n');
		auto line = remaining.substr(0, end);
		remaining.remove_prefix(end == std::string_view::npos ? remaining.size() : end + 1);
		if (end != std::string_view::npos && line.ends_with('\r'))
			line.remove_suffix(1);
		const auto separator = line.find('=');
		if (separator == std::string_view::npos || separator + 1 == line.size() ||
			line.find('\r') != std::string_view::npos)
			return unexpectedError(malformed);
		const auto key = line.substr(0, separator);
		const auto value = path_from_utf8(line.substr(separator + 1));
		if (!value)
			return unexpectedError(value.error());
		if (!value->is_absolute() && (value->has_root_name() || value->has_root_directory()))
			return unexpectedError(malformed);
		auto directory = (file.parent_path() / *value).lexically_normal();
		if (key == "flowui" && result.framework.empty())
			result.framework = std::move(directory);
		else if (key == "assets" && !result.application)
			result.application = std::move(directory);
		else
			return unexpectedError(malformed);
	}
	if (result.framework.empty())
		return unexpectedError(malformed);
	return result;
}

[[nodiscard]] Result<ResourceConfig> discover(const ResourceConfig& config) {
	ResourceConfig effective{.roots = config.roots,
							 .use_platform_defaults = false,
							 .use_build_directory = false,
							 .applicationRoot = config.applicationRoot};
	auto& roots = effective.roots;
	if (config.use_platform_defaults) {
		const auto executable = executablePath();
		const auto directory = config.executable_directory.empty()
								   ? executable.parent_path()
								   : fs::absolute(config.executable_directory);
		if (!executable.empty()) {
			auto recordDirectory = directory;
#if defined(__APPLE__)
			if (directory.filename() == "MacOS" && directory.parent_path().filename() == "Contents")
				recordDirectory = directory.parent_path() / "Resources";
#endif
			auto record = recordDirectory / executable.filename();
			record += ".flowui-roots";
			auto mapping = readMapping(record);
			if (!mapping)
				return unexpectedError(mapping.error());
			if (!mapping->framework.empty()) {
				if (const auto valid = checkDirectory(mapping->framework, Origin::Framework);
					!valid)
					return unexpectedError(valid.error());
				roots.emplace_back(std::move(mapping->framework));
				if (!effective.applicationRoot)
					effective.applicationRoot = std::move(mapping->application);
				return effective;
			}
		}

#if defined(_WIN32)
		if (const wchar_t* root = _wgetenv(L"FLOWUI_RESOURCE_ROOT"); root && *root)
			roots.emplace_back(root);
#else
		if (const char* root = std::getenv("FLOWUI_RESOURCE_ROOT"); root && *root)
			roots.emplace_back(root);
#endif
		append_roots(roots, directory);
		if (config.executable_directory.empty())
			append_roots(roots, module_directory());
#if !defined(_WIN32)
		roots.emplace_back(fs::path("/usr/local/share") / FLOWUI_RESOURCE_SUBDIRECTORY);
		roots.emplace_back(fs::path("/usr/share") / FLOWUI_RESOURCE_SUBDIRECTORY);
#endif
	}
	if (config.use_build_directory) {
		auto build = path_from_utf8(FLOWUI_RESOURCE_BUILD_DIRECTORY);
		if (!build)
			return unexpectedError(build.error());
		roots.emplace_back(std::move(*build));
	}
	return effective;
}

} // namespace

fs::path detail::executable_directory() noexcept try {
	return executablePath().parent_path();
} catch (...) {
	return {};
}

Result<ResourceConfig>
detail::NativeResourceService::frameworkConfig(const ResourceConfig& config) noexcept try {
	return discover(config);
} catch (const fs::filesystem_error&) {
	return unexpectedError(locationError(ErrorCode::AssetOpenFailed, Origin::Framework));
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ResourceLocate));
}

Status detail::NativeResourceService::prepare(const ResourceConfig& config,
											  ResourceLayout& layout) noexcept try {
	if (prepared_)
		return unexpectedError(
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::ResourceLocate));
	auto effective = frameworkConfig(config);
	if (!effective)
		return unexpectedError(effective.error());
	for (auto& directory : effective->roots) {
		if (directory.is_relative())
			directory = directory.empty() ? fs::current_path() : fs::absolute(directory);
	}
	ResourceLayout candidate;
	if (effective->applicationRoot) {
		auto root = ResourceRoot::fromAbsolute(*effective->applicationRoot);
		if (!root)
			return unexpectedError(locationError(root.error().code, Origin::Application));
		auto normalized = root->resolve(".");
		if (!normalized)
			return unexpectedError(normalized.error());
		if (const auto valid = checkDirectory(*normalized, Origin::Application); !valid)
			return unexpectedError(valid.error());
		effective->applicationRoot = std::move(*normalized);
		candidate.application.emplace(std::move(*root));
	}
	candidate.framework = std::move(*effective);
	layout = std::move(candidate);
	prepared_ = true;
	return {};
} catch (const fs::filesystem_error&) {
	return unexpectedError(locationError(ErrorCode::AssetOpenFailed, Origin::Framework));
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ResourceLocate));
}

} // namespace FlowUi
