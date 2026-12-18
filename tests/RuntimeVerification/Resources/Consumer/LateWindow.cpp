#include "../../../cases/runtime/PublicFixture.hpp"
#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"

#include <filesystem>
#include <fstream>

int exerciseLateWindow(const FlowUi::AppConfig& config, const std::filesystem::path& record) {
	using namespace FlowUi;
	using namespace FlowUi::test::runtime;
	using Access = detail::RuntimeTestAccess;
	namespace fs = std::filesystem;

	WindowId second = InvalidWindowId;
	bool secondPresented = false;
	bool mainSurvived = false;
	unsigned presentations = 0;
	const auto result = run(config, buildFixture, [&](AppService& app) {
		return Access::setFrameObservers(
			app, {}, [&](AppService& service, WindowId window) -> Status {
				++presentations;
				if (second == InvalidWindowId) {
					FLOWUI_RUNTIME_CHECK(window == service.mainWindowId());
					// This index owns no Vulkan objects. Keep the main window's live
					// handles intact while forcing a fresh lookup and pipeline build in
					// the next window.
					auto& cache = Access::renderer(Access::runtime(service))
									  .sharedUiResources()
									  .rendererCache;
					FLOWUI_RUNTIME_CHECK(cache.metadataObjectCount() > 0);
					cache = {};
					FLOWUI_RUNTIME_CHECK(std::ofstream(record) << "invalid mapping\n");
					fs::create_directory("other");
					fs::current_path("other");
					FLOWUI_RUNTIME_CHECK(std::ofstream("trace.late"));
					const auto requested =
						service.requestWindow(WindowConfigOverrides{}, buildFixture);
					FLOWUI_RUNTIME_CHECK(requested);
					second = *requested;
				} else if (window == second) {
					secondPresented = true;
				} else if (window == service.mainWindowId() && secondPresented) {
					mainSurvived = true;
				}
				if (mainSurvived || presentations >= 120)
					return service.requestStop();
				return {};
			});
	});
	FLOWUI_RUNTIME_CHECK(completed(result) && secondPresented && mainSurvived);
	return EXIT_SUCCESS;
}
