#include "FlowUi/Private/Providers/resources/native/NativeResourceService.hpp"

#include <string>

namespace {
[[nodiscard]] bool matches(const FlowUi::Result<std::filesystem::path>& path,
						   std::string_view expected) {
	if (!path)
		return false;
	const auto bytes = FlowUi::read_file_bytes(*path);
	return bytes && std::string(bytes->begin(), bytes->end()) == expected;
}
} // namespace

int main() {
	FlowUi::detail::NativeResourceService service;
	FlowUi::detail::ResourceLayout layout;
	if (!service.prepare({}, layout) || !layout.application)
		return 1;
	const bool matched =
		matches(layout.application->resolve("hero.png"), "image-" FLOWUI_FIXTURE_RELEASE) &&
		matches(FlowUi::locate_resource("fonts/Inter.arfont", layout.framework),
				"font-" FLOWUI_FIXTURE_RELEASE);
	service.shutdown();
	return matched ? 0 : 2;
}
