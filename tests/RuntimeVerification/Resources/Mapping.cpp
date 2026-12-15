#include "../../TestHarness.hpp"
#include "FlowUi/Private/Providers/resources/native/NativeResourceService.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <source_location>
#include <string>
#include <string_view>

namespace {

using namespace FlowUi;
using namespace FlowUi::test;
using NativeService = detail::NativeResourceService;
using Layout = detail::ResourceLayout;
namespace fs = std::filesystem;
using namespace std::string_literals;

constexpr std::uint64_t recordOrigin = 1;
constexpr std::uint64_t frameworkOrigin = 2;
constexpr std::uint64_t applicationOrigin = 3;

void writeFile(const fs::path& path, std::string_view contents) {
	fs::create_directories(path.parent_path());
	std::ofstream output(path, std::ios::binary);
	output << contents;
	output.close();
	FLOWUI_CHECK(output);
}

void setEnvironmentRoot(const fs::path& directory) {
#if defined(_WIN32)
	FLOWUI_CHECK(_wputenv_s(L"FLOWUI_RESOURCE_ROOT", directory.c_str()) == 0);
#else
	FLOWUI_CHECK(setenv("FLOWUI_RESOURCE_ROOT", directory.c_str(), 1) == 0);
#endif
}

template <class Value>
void expectError(const Result<Value>& result, ErrorCode code, std::uint64_t origin = 0,
				 ErrorSite site = ErrorSite::ResourceLocate,
				 std::source_location location = std::source_location::current()) {
	check(!result && result.error().code == code && result.error().site == site &&
			  result.error().subject == origin,
		  "unexpected resource result", location.file_name(), static_cast<int>(location.line()));
}

struct Fixture {
	const fs::path original = fs::current_path();
	const fs::path root =
		original / ("resource-mapping-" +
					std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	const fs::path prefix = root / "installed";
	const fs::path runtime = prefix / "bin";
	const fs::path pack = prefix / "private";
	const fs::path assets = prefix / fs::path(u8" app = 資料");
	const fs::path environment = root / "environment";
	const fs::path record;
	ResourceConfig config{.executable_directory = runtime};

	explicit Fixture(const fs::path& executable)
		: record(runtime / (executable.filename().native() + fs::path(".flowui-roots").native())) {
		FLOWUI_CHECK(fs::create_directory(root));
		fs::create_directories(runtime);
		writeFile(assets / "hero", "application");
		writeFile(pack / "probe", "framework");
		writeFile(environment / "probe", "wrong");
		writeFile(root / "decoy/probe", "wrong");
		setEnvironmentRoot(environment);
		fs::current_path(root / "decoy");
	}

	~Fixture() {
		std::error_code error;
		fs::current_path(original, error);
		fs::remove_all(root, error);
	}

	[[nodiscard]] Layout prepare() const {
		NativeService service;
		Layout candidate;
		FLOWUI_CHECK(service.prepare(config, candidate));
		FLOWUI_CHECK(!candidate.framework.use_platform_defaults &&
					 !candidate.framework.use_build_directory);
		service.shutdown();
		return candidate;
	}

	void reject(ErrorCode code, std::uint64_t origin,
				std::source_location location = std::source_location::current()) const {
		NativeService service;
		Layout candidate;
		expectError(service.prepare(config, candidate), code, origin, ErrorSite::ResourceLocate,
					location);
		FLOWUI_CHECK(!candidate.application && candidate.framework.roots.empty());
		service.shutdown();
	}

	[[nodiscard]] std::string relativeAssets() const {
		return "assets=../" + requireValue(path_to_utf8(assets.filename()));
	}
};

void exercise(Fixture& fixture, std::string_view scenario) {
	auto& config = fixture.config;
	const auto& record = fixture.record;
	const auto& pack = fixture.pack;
	const auto& assets = fixture.assets;
	const std::string frameworkLine = "flowui=../private";
	const auto recordText = fixture.relativeAssets() + "\n" + frameworkLine + "\n";

	if (scenario == "L01") {
		writeFile(record, recordText);
		const auto moved = fixture.root / "replacement";
		fs::rename(fixture.prefix, moved);
		config.executable_directory = moved / "bin";
		const auto layout = fixture.prepare();
		FLOWUI_CHECK(layout.application);
		FLOWUI_CHECK(requireValue(layout.application->resolve("hero")) ==
					 moved / assets.filename() / "hero");
		FLOWUI_CHECK(requireValue(locate_resource("probe", layout.framework)) ==
					 moved / "private/probe");
	} else if (scenario == "L02") {
		for (const auto& contents : {recordText, frameworkLine + "\r\n" + fixture.relativeAssets(),
									 frameworkLine + "\n" + fixture.relativeAssets() + "\n"}) {
			writeFile(record, contents);
			const auto layout = fixture.prepare();
			FLOWUI_CHECK(layout.application &&
						 requireValue(layout.application->resolve(".")) == assets);
			FLOWUI_CHECK(layout.framework.roots.size() == 1 &&
						 layout.framework.roots.front() == pack);
		}
	} else if (scenario == "L03") {
		constexpr std::size_t sizeLimit = 64 * 1024;
		std::string exact = "flowui=";
		exact.append(sizeLimit - frameworkLine.size(), '/');
		exact.replace(7, 1, ".");
		exact += "../private";
		FLOWUI_CHECK(exact.size() == sizeLimit);
		writeFile(record, exact);
		FLOWUI_CHECK(fixture.prepare().framework.roots.front() == pack);
		for (const auto& text :
			 {""s, "assets=."s, "flowui="s, "flowui"s, "flowui=\0."s, "flowui=\xC0\x80"s,
			  "flowui=.\r"s, recordText + "bad=.", recordText + "\n", recordText + "assets=.",
			  recordText + "flowui=.", recordText + "assets=", exact + "\n"}) {
			writeFile(record, text);
			fixture.reject(ErrorCode::AssetPayloadInvalid, recordOrigin);
			expectError(locate_resource("probe", config), ErrorCode::AssetPayloadInvalid,
						recordOrigin);
		}
	} else if (scenario == "L04") {
		fs::create_directory(record);
		fixture.reject(ErrorCode::AssetOpenFailed, recordOrigin);
		fs::remove(record);
		writeFile(record, "flowui=missing");
		fixture.reject(ErrorCode::AssetNotFound, frameworkOrigin);
		writeFile(record, "flowui=../private/probe");
		fixture.reject(ErrorCode::AssetOpenFailed, frameworkOrigin);
		writeFile(record, frameworkLine + "\nassets=missing");
		fixture.reject(ErrorCode::AssetNotFound, applicationOrigin);
		writeFile(record, frameworkLine + "\nassets=../private/probe");
		fixture.reject(ErrorCode::AssetOpenFailed, applicationOrigin);
#if !defined(_WIN32)
		fs::permissions(record, fs::perms::none);
		if (!std::ifstream(record))
			fixture.reject(ErrorCode::AssetOpenFailed, recordOrigin);
		fs::permissions(record, fs::perms::owner_all);
		writeFile(record, recordText);
		for (const auto& directory : {pack, assets}) {
			fs::permissions(directory, fs::perms::none);
			if (!std::ifstream(directory / (directory == pack ? "probe" : "hero")))
				fixture.reject(ErrorCode::AssetOpenFailed,
							   directory == pack ? frameworkOrigin : applicationOrigin);
			fs::permissions(directory, fs::perms::owner_all);
		}
#endif
	} else if (scenario == "L05") {
		writeFile(record, recordText);
		config.roots = {fixture.root / "first", fixture.root / "second"};
		for (const auto& overrideRoot : config.roots)
			writeFile(overrideRoot / "probe", "override");
		for (const auto& directory : {config.roots.front(), config.roots.back(), pack}) {
			FLOWUI_CHECK(requireValue(locate_resource("probe", config)) == directory / "probe");
			fs::remove(directory / "probe");
		}
		expectError(locate_resource("probe", config), ErrorCode::AssetNotFound);
		expectError(locate_resource("hero", config), ErrorCode::AssetNotFound);
		expectError(locate_resource("fonts/Inter.arfont", config), ErrorCode::AssetNotFound);
	} else if (scenario == "L06") {
		writeFile(record, frameworkLine + "\nassets=missing");
		FLOWUI_CHECK(requireValue(locate_resource("probe", config)) == pack / "probe");
		config.applicationRoot = assets;
		const auto selected = fixture.prepare();
		FLOWUI_CHECK(selected.application &&
					 requireValue(selected.application->resolve(".")) == assets);
		writeFile(record, recordText);
		config.applicationRoot = fs::path{};
		fixture.reject(ErrorCode::AssetPathEmpty, applicationOrigin);
		config.applicationRoot = "relative";
		fixture.reject(ErrorCode::AssetPathInvalid, applicationOrigin);
		config.applicationRoot = fixture.root / "missing";
		fixture.reject(ErrorCode::AssetNotFound, applicationOrigin);
		config.applicationRoot = assets;
		writeFile(record, recordText + "wrong=.");
		fixture.reject(ErrorCode::AssetPayloadInvalid, recordOrigin);
	} else if (scenario == "L07") {
		const auto legacy = requireValue(NativeService::frameworkConfig(config));
		FLOWUI_CHECK(legacy.roots.size() >= 3 && legacy.roots.front() == fixture.environment);
		const auto& executableCandidate = legacy.roots[1];
		const auto subdirectory = executableCandidate.lexically_relative(fixture.runtime);
		const auto ancestor = fixture.prefix / "share" / subdirectory;
		writeFile(executableCandidate / "probe", "local");
		writeFile(ancestor / "probe", "parent");
		for (const auto& location : {fixture.environment, executableCandidate, ancestor}) {
			FLOWUI_CHECK(requireValue(locate_resource("probe", config)) == location / "probe");
			fs::remove(location / "probe");
		}
		config.executable_directory.clear();
		const auto withModule = requireValue(NativeService::frameworkConfig(config));
		FLOWUI_CHECK(withModule.roots.size() > legacy.roots.size());
		FLOWUI_CHECK(withModule.roots.back() == legacy.roots.back());
#if !defined(_WIN32)
		FLOWUI_CHECK(legacy.roots[legacy.roots.size() - 2].lexically_relative("/usr/share") ==
					 subdirectory);
#endif
	} else if (scenario == "L08") {
		for (const bool platform : {true, false}) {
			for (const bool build : {true, false}) {
				config.use_platform_defaults = platform;
				config.use_build_directory = build;
				fs::remove(record);
				const auto legacy = fixture.prepare();
				FLOWUI_CHECK(legacy.framework.roots.empty() == (!platform && !build));
				if (platform)
					FLOWUI_CHECK(legacy.framework.roots.front() == fixture.environment);
				if (build)
					FLOWUI_CHECK(
						fs::is_regular_file(legacy.framework.roots.back() / "fonts/Inter.arfont"));
				writeFile(record, recordText);
				const auto layout = fixture.prepare();
				FLOWUI_CHECK(layout.application.has_value() == platform);
				if (platform)
					FLOWUI_CHECK(layout.framework.roots.size() == 1 &&
								 layout.framework.roots.front() == pack);
				else
					FLOWUI_CHECK(layout.framework.roots == legacy.framework.roots);
			}
		}
	} else if (scenario == "L09") {
		writeFile(record, "malformed");
		FLOWUI_CHECK(requireValue(locate_resource(pack / "probe", config)) == pack / "probe");
		expectError(locate_resource(pack / "missing", config), ErrorCode::AssetNotFound);
		expectError(locate_resource("../probe", config), ErrorCode::AssetPathEmpty);
		expectError(locate_resource("", config), ErrorCode::AssetPathEmpty);
		FLOWUI_CHECK(config.roots.empty() && !config.applicationRoot &&
					 config.use_platform_defaults);
	} else if (scenario == "L10") {
		writeFile(record, "");
		FLOWUI_CHECK(requireValue(read_file_bytes(record)).empty());
		for (const auto& path : {pack, pack / "missing"})
			expectError(read_file_bytes(path), ErrorCode::AssetOpenFailed, 0,
						ErrorSite::ResourceReadFile);
#if defined(__linux__)
		// sysfs exposes one page of nominal size but returns a shorter CPU-list payload.
		const fs::path shortRead = "/sys/devices/system/cpu/online";
		std::error_code error;
		if (fs::file_size(shortRead, error) == 4096 && !error && std::ifstream(shortRead))
			expectError(read_file_bytes(shortRead), ErrorCode::AssetReadFailed, 0,
						ErrorSite::ResourceReadFile);
#endif
	} else if (scenario == "L11") {
		config.roots = {"relative"};
		writeFile("relative/other", "snapshot");
		writeFile(record, recordText);
		const auto initial = fixture.prepare();
		fs::current_path(fixture.root);
		setEnvironmentRoot(assets);
		writeFile(record, "flowui=../../environment");
		FLOWUI_CHECK(requireValue(locate_resource("other", initial.framework)) ==
					 fixture.root / "decoy/relative/other");
		FLOWUI_CHECK(requireValue(locate_resource("probe", initial.framework)) == pack / "probe");
		const auto next = fixture.prepare();
		FLOWUI_CHECK(!next.application);
		FLOWUI_CHECK(requireValue(locate_resource("probe", next.framework)) ==
					 fixture.environment / "probe");
	} else if (scenario == "L12") {
		writeFile(record, frameworkLine);
		FLOWUI_CHECK(!fixture.prepare().application);
		writeFile(record, frameworkLine + "\nassets=" + requireValue(path_to_utf8(assets)));
		const auto selected = fixture.prepare();
		FLOWUI_CHECK(selected.application &&
					 requireValue(selected.application->resolve(".")) == assets);
		fs::remove(record);
		FLOWUI_CHECK(!fixture.prepare().application && !fs::exists(record));
		FLOWUI_CHECK(requireValue(locate_resource("probe", config)) ==
					 fixture.environment / "probe");
	} else {
		throw std::invalid_argument("Unknown resource discovery scenario");
	}
}

} // namespace

int main(int argumentCount, char** arguments) {
	Runner runner;
	const auto run = [&](std::string_view scenario) {
		runner.run(scenario, [&] {
			Fixture fixture(arguments[0]);
			exercise(fixture, scenario);
		});
	};
	if (argumentCount == 2) {
		run(arguments[1]);
	} else {
		for (const auto* scenario :
			 {"L01", "L02", "L03", "L04", "L05", "L06", "L07", "L08", "L09", "L10", "L11", "L12"})
			run(scenario);
	}
	return runner.finish();
}
