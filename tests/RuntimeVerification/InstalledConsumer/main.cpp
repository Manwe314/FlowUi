#include "../PublicFixture.hpp"
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "FlowUi/Public/Core/resources/Resources.hpp"
#if FLOWUI_RENDERER_VULKAN
#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"
#endif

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

static_assert(requires(AppConfig config) {
	{ config.platform } -> std::same_as<PlatformOptions&>;
	{ config.execution } -> std::same_as<ExecutionOptions&>;
	{ run(config, MoveOnlyBuilder{}) } noexcept -> std::same_as<RunResult>;
});
#if FLOWUI_RENDERER_VULKAN
static_assert(requires(AppConfig config, vulkan::Options options) {
	{ vulkan::run(config, options, MoveOnlyBuilder{}) } noexcept -> std::same_as<RunResult>;
});
#endif
} // namespace

int main() {
	FLOWUI_RUNTIME_CHECK(rendererBuildInformation().contractRevision == 6u);
	AppConfig config;
	config.resources.use_build_directory = false;
	config.window.width = 200;
	config.window.height = 140;
	config.renderer.enableValidation = false;
	const auto font = locate_resource("fonts/Inter.arfont", config.resources);
	FLOWUI_RUNTIME_CHECK(font && read_file_bytes(*font));
#if FLOWUI_RENDERER_VULKAN
	const auto shader = locate_resource("shaders/flowui_ui_solid.vert.spv", config.resources);
	FLOWUI_RUNTIME_CHECK(shader && read_file_bytes(*shader));

	vulkan::Options options;
	options.enableValidation = false;
	options.enableDebugUtils = false;
#endif
	static unsigned mainBuilderCalls = 0, setupCalls = 0, secondaryCalls = 0;
	static WindowId reserved = InvalidWindowId;
	static bool multipleWindows = false;
	auto build = [builder = MoveOnlyBuilder{std::make_unique<unsigned>()}](
					 AppService& app, UiManager& ui) mutable -> Status {
		builder(app, ui);
		++mainBuilderCalls;
		if (mainBuilderCalls >= 2 && (!multipleWindows || secondaryCalls > 0))
			return app.requestStop();
		FLOWUI_RUNTIME_CHECK(mainBuilderCalls < 120);
		return {};
	};
	const auto setup = [](AppService& app) {
		++setupCalls;
		multipleWindows = app.supportsMultipleWindows();
#if FLOWUI_RENDERER_VULKAN
		FLOWUI_RUNTIME_CHECK(multipleWindows);
#endif
		if (!multipleWindows)
			return;
		const auto requested = app.requestWindow(
			WindowConfigOverrides{.title = "Installed runtime secondary"}, ServiceResourceElement{},
			[&app](ElementBuilder<ServiceResourceElement>&, WindowId window) {
				FLOWUI_RUNTIME_CHECK(app.hasWindow(reserved) && window == reserved);
				++secondaryCalls;
			});
		FLOWUI_RUNTIME_CHECK(requested && !app.hasWindow(*requested));
		reserved = *requested;
	};
#if FLOWUI_RENDERER_VULKAN
	const auto outcome = vulkan::run(config, options, std::move(build), setup);
#else
	const auto outcome = run(config, std::move(build), setup);
#endif
	if (std::holds_alternative<RunAccepted>(outcome)) {
		FLOWUI_RUNTIME_CHECK(setupCalls == 0 && mainBuilderCalls == 0 && secondaryCalls == 0);
		return EXIT_SUCCESS;
	}
	const auto status = completed(outcome);
	if (!status) {
		const auto message = status.error().message();
		std::fprintf(stderr, "Installed runtime: %.*s\n", static_cast<int>(message.size()),
					 message.data());
	}
	FLOWUI_RUNTIME_CHECK(status && setupCalls == 1 && mainBuilderCalls >= 2 &&
						 (multipleWindows ? secondaryCalls >= 1 : secondaryCalls == 0));
	return EXIT_SUCCESS;
}
