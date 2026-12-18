#include "FlowUi/Public/Core/Service/resources/Resources.hpp"
#include <chrono>
#include <fstream>
#include "../../support/Checks.hpp"

int main() {
	using namespace FlowUi;
	const auto temporary =
		std::filesystem::temp_directory_path() /
		("flowui-resources-" +
		 std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
	struct Cleanup {
		std::filesystem::path directory;
		~Cleanup() {
			std::error_code error;
			std::filesystem::remove_all(directory, error);
		}
	} cleanup{temporary};
	const auto unicode_name = std::filesystem::path(u8"fonts/日本語-é.bin");
	const auto first = temporary / "first";
	const auto second = temporary / "second";
	for (const auto& root : {first, second}) {
		std::filesystem::create_directories(root / "fonts");
		std::ofstream(root / unicode_name, std::ios::binary) << "font-data";
	}
	ResourceConfig config{
		.roots = {first, second}, .use_platform_defaults = false, .use_build_directory = false};
	const auto check = [](bool condition, const char* message,
                          std::source_location location = std::source_location::current()) {
        FlowUi::test::requireCheck(condition, message, location);
    };
    const auto found = locate_resource(unicode_name, config);
	check(found && *found == first / unicode_name, "Explicit resource root precedence failed");
	const auto encodedName = path_to_utf8(unicode_name);
	const auto decodedName = encodedName ? path_from_utf8(*encodedName)
		: Result<std::filesystem::path>{unexpectedError(encodedName.error())};
	check(decodedName && *decodedName == unicode_name,
		  "UTF-8 path round trip failed");
	const auto bytes = read_file_bytes(first / unicode_name);
	check(bytes && std::string(bytes->begin(), bytes->end()) == "font-data",
		  "Native Unicode file loading failed");
	const auto emptyFile = first / "empty.bin";
	std::ofstream(emptyFile, std::ios::binary).close();
	const auto emptyBytes = read_file_bytes(emptyFile);
	check(emptyBytes && emptyBytes->empty(), "Empty file was not a successful empty read");
	const auto directoryRead = read_file_bytes(first);
	check(!directoryRead, "Directory was accepted as file bytes");
	check(!locate_resource("../escape", config), "Parent traversal accepted");
	check(!locate_resource("missing", config), "Missing resource accepted");
	check(!read_file_bytes(first / "missing"), "Missing file accepted");
	check(locate_resource(first / unicode_name, config).has_value(),
		  "Absolute resource override failed");
	config.roots.clear();
	config.use_platform_defaults = true;
	config.executable_directory = temporary / "installed" / "bin";
	const auto packaged = temporary / "installed" / "share" / FLOWUI_TEST_RESOURCE_SUBDIRECTORY / "fonts";
	std::filesystem::create_directories(packaged);
	std::ofstream(packaged / "test.bin") << "packaged";
	check(locate_resource("fonts/test.bin", config).has_value(),
		  "Relocatable platform resource discovery failed");
#if FLOWUI_CONFIG_RENDERER_VULKAN
	check(locate_resource("shaders/flowui_ui_solid.vert.spv").has_value(),
		  "Automatic shader staging failed");
#endif
	check(locate_resource("fonts/Inter.arfont").has_value(),
		  "Automatic default font staging failed");
	FlowUi::test::checkpoint("B03");
	return FlowUi::test::finish();
}
