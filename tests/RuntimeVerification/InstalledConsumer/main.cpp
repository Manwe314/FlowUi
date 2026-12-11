#include "../PublicFixture.hpp"
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "FlowUi/Public/Core/resources/Resources.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"

#include <memory>

namespace {
using namespace FlowUi;
using namespace FlowUi::test::runtime;

struct MoveOnlyBuilder {
	std::unique_ptr<unsigned> count;
	void operator()(AppService& app, UiManager& ui) {
		buildFixture(app, ui);
		FLOWUI_RUNTIME_CHECK(++*count > 0);
	}
};

static_assert(requires(AppConfig config, vulkan::Options options) {
	{ run(config, MoveOnlyBuilder{}) } -> std::same_as<Status>;
	{ vulkan::run(config, options, MoveOnlyBuilder{}) } -> std::same_as<Status>;
});
} // namespace

int main() {
	AppConfig config;
	config.resources.use_build_directory = false;
	config.window.width = 200;
	config.window.height = 140;
	config.renderer.enableValidation = false;
	const auto font = locate_resource("fonts/Inter.arfont", config.resources);
	const auto shader = locate_resource("shaders/flowui_ui_solid.vert.spv", config.resources);
	FLOWUI_RUNTIME_CHECK(font && shader && read_file_bytes(*font));

	vulkan::Options options;
	options.enableValidation = false;
	options.enableDebugUtils = false;
	unsigned mainBuilderCalls = 0, setupCalls = 0, secondaryCalls = 0;
	WindowId reserved = InvalidWindowId;
	const auto status = vulkan::run(
		config, options,
		[&, builder = MoveOnlyBuilder{std::make_unique<unsigned>()}](
			AppService& app, UiManager& ui) mutable -> Status {
			builder(app, ui);
			++mainBuilderCalls;
			if (mainBuilderCalls >= 2 && secondaryCalls > 0)
				return app.requestStop();
			FLOWUI_RUNTIME_CHECK(mainBuilderCalls < 120);
			return {};
		},
		[&](AppService& app) {
			++setupCalls;
			const auto requested = app.requestWindow(
				WindowConfigOverrides{.title = "Installed runtime secondary"},
				ServiceResourceElement{},
				[&](ElementBuilder<ServiceResourceElement>&, WindowId window) {
					FLOWUI_RUNTIME_CHECK(app.hasWindow(reserved) && window == reserved);
					++secondaryCalls;
				});
			FLOWUI_RUNTIME_CHECK(requested && !app.hasWindow(*requested));
			reserved = *requested;
		});
	if (!status) {
		const auto message = status.error().message();
		std::fprintf(stderr, "Installed runtime: %.*s\n", static_cast<int>(message.size()),
					 message.data());
	}
	FLOWUI_RUNTIME_CHECK(status && setupCalls == 1 && mainBuilderCalls >= 2 && secondaryCalls >= 1);
	return EXIT_SUCCESS;
}
