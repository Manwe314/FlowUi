#include "../../support/Results.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"

#include <chrono>
#include <concepts>
#include <fstream>

namespace {
using namespace FlowUi;
using test::requireValue;
namespace fs = std::filesystem;
using namespace std::string_view_literals;

static_assert(requires(const ResourceRoot& root, const fs::path& path) {
	{ ResourceRoot::fromAbsolute(path) } noexcept -> std::same_as<Result<ResourceRoot>>;
	{ root.resolve("file") } noexcept -> std::same_as<Result<fs::path>>;
});
static_assert(std::copyable<ResourceRoot>);

template <class Value>
void reject(const Result<Value>& result, ErrorCode code = ErrorCode::AssetPathInvalid) {
	FLOWUI_CHECK(!result && result.error().code == code &&
				 result.error().site == ErrorSite::ResourceLocate);
}

struct Workspace {
	const fs::path original = fs::current_path();
	const fs::path directory =
		original /
		("root-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	~Workspace() {
		std::error_code error;
		fs::current_path(original, error);
		fs::remove_all(directory, error);
	}
};

int exercise(std::string_view scenario) {
	const Workspace files;
	const auto& directory = files.directory;
	const auto root = requireValue(ResourceRoot::fromAbsolute(directory));
	if (scenario == "P01") {
		const ResourceConfig legacy{{directory}, directory, false, false};
		FLOWUI_CHECK(!legacy.applicationRoot && legacy.roots.front() == directory);
	} else if (scenario == "P02") {
		const auto path = requireValue(root.resolve("assets/hero.png"));
		FLOWUI_CHECK(!fs::exists(directory) && path == directory / "assets/hero.png");
		FLOWUI_CHECK(fs::create_directories(path.parent_path()) && !fs::exists(path));
	} else if (scenario == "P03") {
		reject(ResourceRoot::fromAbsolute({}), ErrorCode::AssetPathEmpty);
		reject(ResourceRoot::fromAbsolute("relative"));
		reject(ResourceRoot::fromAbsolute("C:drive"));
		reject(ResourceRoot::fromAbsolute(directory / fs::path("nul\0name"sv)));
		const auto volume = requireValue(ResourceRoot::fromAbsolute(directory.root_path()));
		FLOWUI_CHECK(requireValue(volume.resolve(".")) == directory.root_path());
	} else if (scenario == "P04") {
		for (auto name : {"foo//./bar/", "a/b/../../foo/bar", "a\\..\\foo\\bar"})
			FLOWUI_CHECK(requireValue(root.resolve(name)) == directory / "foo/bar");
		for (auto name : {".", "a/..", "a//b\\../.."})
			FLOWUI_CHECK(requireValue(root.resolve(name)) == directory);
	} else if (scenario == "P05") {
		reject(root.resolve(""), ErrorCode::AssetPathEmpty);
		reject(root.resolve("ok\0oops"sv));
		for (auto name : {"/file", "\\file", "\\\\host\\x", "D:/x", "a:relative", "dir/c:x"})
			reject(root.resolve(name));
	} else if (scenario == "P06") {
		for (auto name : {"../x", "a/../../x", "../back/x", "a\\../..\\x"})
			reject(root.resolve(name));
		FLOWUI_CHECK(requireValue(root.resolve("a/../x")) == directory / "x");
	} else if (scenario == "P07") {
		for (auto name : {" = é/日本語 💡", "Case", "case"}) {
			const auto resolved = requireValue(root.resolve(name));
			FLOWUI_CHECK(requireValue(path_to_utf8(resolved.lexically_relative(directory))) ==
						 name);
			fs::create_directories(resolved.parent_path());
			std::ofstream(resolved) << name;
			const auto read = requireValue(read_file_bytes(resolved));
			FLOWUI_CHECK(std::string(read.begin(), read.end()) == name);
		}
		for (auto name : {"\xc0\x80", "\xe2", "\xed\xa0\x80", "\xf4\x90\x80\x80", "\x80", "\xc2."})
			reject(root.resolve(name));
	} else if (scenario == "P08") {
		const auto moved = [&] {
			auto original = requireValue(ResourceRoot::fromAbsolute(directory / "folder/.."));
			auto copy = original;
			return ResourceRoot(std::move(copy));
		}();
		const auto result = requireValue(moved.resolve(std::string("held")));
		FLOWUI_CHECK(fs::create_directory(directory));
		fs::current_path(directory);
		FLOWUI_CHECK(result == directory / "held" && requireValue(moved.resolve("held")) == result);
	} else if (scenario == "P09") {
		for (auto target : {"first", "second"}) {
			fs::create_directories(directory / target);
			std::error_code error;
			fs::create_directory_symlink(directory / target, directory / "link", error);
			if (error == std::errc::operation_not_permitted)
				return 77;
			FLOWUI_CHECK(!error);
			FLOWUI_CHECK(requireValue(root.resolve("link/file")) == directory / "link/file");
			FLOWUI_CHECK(fs::remove(directory / "link"));
		}
	} else {
		return EXIT_FAILURE;
	}
	return EXIT_SUCCESS;
}
} // namespace

int main(int argumentCount, char** arguments) {
    if (argumentCount != 2)
        return EXIT_FAILURE;
    if (const int result = exercise(arguments[1]); result != EXIT_SUCCESS)
        return result;
    FlowUi::test::checkpoint(arguments[1]);
    return FlowUi::test::finish();
}
