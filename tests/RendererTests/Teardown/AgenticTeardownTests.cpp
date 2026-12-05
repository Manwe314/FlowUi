#include "FlowUi.hpp"
#include "FlowUi/Private/Core/application/AppConstructionBridge.hpp"
#include "TestHarness.hpp"
#include "devSystems/devAgenticWorkflow/AgenticLocalTransport.hpp"
#include "devSystems/devAgenticWorkflow/AgenticManifest.hpp"
#include "devSystems/devAgenticWorkflow/AgenticService.hpp"
#include "recording/RecordingRendererService.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <future>
#include <iterator>
#include <string>
#include <thread>

namespace {
using namespace FlowUi;
namespace agentic = devSystems::agentic;
namespace recording = test::recording_resources;
using Bridge = detail::AppConstructionBridge;

struct TemporaryStore {
	std::filesystem::path path;
	TemporaryStore()
		: path(std::filesystem::temp_directory_path() /
			   ("flowui-h03-workers-" +
				std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))) {}
	~TemporaryStore() noexcept {
		std::error_code error;
		std::filesystem::remove_all(path, error);
	}
};

struct ShutdownObservation {
	agentic::AgenticWorkflowService* service = nullptr;
	bool awaitingPublicationFailure = false;
	bool publicationFailed = false;
	bool workersJoinedAtFailure = false;
	bool fatal = false;
	static void observe(void* state, const ErrorEventView& event) noexcept {
		auto& observation = *static_cast<ShutdownObservation*>(state);
		observation.fatal |= event.kind == ErrorEventKind::Fatal;
		if (observation.awaitingPublicationFailure &&
			event.error.code == ErrorCode::AgenticPublicationFailed) {
			observation.awaitingPublicationFailure = false;
			observation.publicationFailed = true;
			observation.workersJoinedAtFailure =
				observation.service && observation.service->shutdownQuiescent();
		}
	}
};

[[nodiscard]] AppConfig configuration(const TemporaryStore& store, ShutdownObservation& observation,
									  bool failPublication) {
	AppConfig configuration;
	configuration.window.width = 160;
	configuration.window.height = 100;
	configuration.resources.roots.emplace_back(
		std::filesystem::path(FLOWUI_RECORDING_SOURCE_DIRECTORY) / "assets");
	configuration.dev.enabled = true;
	configuration.errors.observer.mode = ErrorReportingMode::SinkOnly;
	configuration.errors.observer.sink = {&observation, &ShutdownObservation::observe};
	configuration.agentic_workflow.store_path = store.path;
	configuration.agentic_workflow.application_id = "flowui.h03.workers";
	configuration.agentic_workflow.application_revision = "terminal-release";
	configuration.agentic_workflow.run_id = failPublication ? "h03-publish" : "h03-workers";
	configuration.agentic_workflow.enabled = true;
	configuration.agentic_workflow.local_attachment_enabled = true;
	configuration.agentic_workflow.visual_capture_enabled = false;
	return configuration;
}

[[nodiscard]] agentic::AgenticLocalEndpoint
endpointFor(const TemporaryStore& store, const agentic::AgenticCapabilities& capabilities) {
	std::ifstream stream(store.path / "runtime/instances" / (capabilities.run_id + ".json"),
						 std::ios::binary);
	const std::string bytes{std::istreambuf_iterator<char>(stream), {}};
	const auto descriptor = test::requireValue(agentic::parse_json(bytes));
	agentic::AgenticLocalEndpoint endpoint;
	endpoint.endpoint = descriptor.find("endpoint")->string_or();
	endpoint.run_id = descriptor.find("run_id")->string_or();
	endpoint.nonce = descriptor.find("nonce")->string_or();
	endpoint.timeout_ms = 2500;
	return endpoint;
}

void render(App& app) {
	FLOWUI_CHECK(app.pollEvents());
	FLOWUI_CHECK(app.beginFrame());
	FLOWUI_CHECK(app.endFrame());
	FLOWUI_CHECK(app.drawFrame());
}

void configuredWorkersQuiesce(bool failPublication) {
	TemporaryStore store;
	ShutdownObservation observation;
	auto app =
		test::requireValue(makeApplication(configuration(store, observation, failPublication)));
	auto& service = test::requireValue(app.agentic_workflow()).get();
	observation.service = &service;
	const auto capabilities = test::requireValue(service.capabilities());
	FLOWUI_CHECK(capabilities.enabled && capabilities.local_attachment);
	FLOWUI_CHECK(!service.admissionQuiescent() && !service.shutdownQuiescent());
	auto* provider = recording::RendererService::activeService();
	FLOWUI_CHECK(provider);

	const auto endpoint = endpointFor(store, capabilities);
	agentic::AgenticCommandRequest discover;
	discover.request_id = "h03-worker-discovery";
	discover.operation = "capabilities";
	auto discovery = std::async(std::launch::async, [endpoint, discover] {
		return agentic::send_local_command(endpoint, agentic::encode_command_request(discover));
	});
	const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
	while (discovery.wait_for(std::chrono::milliseconds(0)) != std::future_status::ready &&
		   std::chrono::steady_clock::now() < deadline) {
		render(app);
		std::this_thread::yield();
	}
	FLOWUI_CHECK(discovery.wait_for(std::chrono::milliseconds(0)) == std::future_status::ready);
	const auto response = test::requireValue(discovery.get());
	FLOWUI_CHECK(response.find("operation_status")->string_or() == "completed");

	agentic::AgenticCaptureRequest capture;
	capture.limits = capabilities.limits;
	capture.performance = capture.runtime_diagnostics = capture.memory = capture.visual =
		agentic::SectionRequirement::omit;
	capture.window_ids = {app.mainWindowId()};
	capture.measurement_ticks = 5;
	capture.duration_ns = 5'000'000'000ull;
	capture.maximum_expected_tick_cadence = 30;
	capture.idempotency_key = "h03-live-worker-shutdown";
	const auto job = test::requireValue(service.request_capture(capture));
	render(app);
	FLOWUI_CHECK(service.query_job(job));

	agentic::AgenticStore retainedStore(store.path);
	const auto run = test::requireValue(retainedStore.resolve_run(capabilities.run_id));
	if (failPublication) {
		FLOWUI_CHECK(std::filesystem::remove(run / "session.json"));
		FLOWUI_CHECK(std::filesystem::create_directory(run / "session.json"));
		observation.awaitingPublicationFailure = true;
	}

	discover.request_id = "h03-command-at-stop";
	auto outstanding = std::async(std::launch::async, [endpoint, discover] {
		return agentic::send_local_command(endpoint, agentic::encode_command_request(discover));
	});
	auto permit = test::requireValue(Bridge::prepareCleanup(app));
	FLOWUI_CHECK(service.admissionQuiescent());
	FLOWUI_CHECK(!service.shutdownQuiescent()); // The actual publication jthread is still owned.
	FLOWUI_CHECK(outstanding.wait_for(std::chrono::seconds(5)) == std::future_status::ready);
	const auto stoppedResponse = outstanding.get();
	if (stoppedResponse)
		FLOWUI_CHECK(stoppedResponse->find("operation_status"));
	// An already admitted handler may finish before the stop barrier. A later request cannot.
	const auto lateResponse =
		agentic::send_local_command(endpoint, agentic::encode_command_request(discover));
	FLOWUI_CHECK(!lateResponse || lateResponse->find("operation_status")->string_or() == "failed");
	FLOWUI_CHECK(!service.request_capture(capture));

	if (!failPublication) {
		FLOWUI_CHECK(service.shutdown());
		FLOWUI_CHECK(service.shutdownQuiescent());
	}
	FLOWUI_CHECK(Bridge::disposeCleanup(app, std::move(permit)));
	const auto& live = provider->resourceOps().counters().live;
	FLOWUI_CHECK(std::all_of(live.begin(), live.end(), [](uint64_t count) { return count == 0; }));
	FLOWUI_CHECK(provider->terminalReleaseSnapshot().ownedWindows == 0);
	FLOWUI_CHECK(!observation.fatal);
	FLOWUI_CHECK(!std::filesystem::exists(store.path / "runtime/instances" /
										  (capabilities.run_id + ".json")));
	if (failPublication) {
		FLOWUI_CHECK(observation.publicationFailed && observation.workersJoinedAtFailure);
		std::puts("H03PASS F08.agentic-publication-failure-after-worker-join");
	} else {
		const auto status = test::requireValue(retainedStore.queryRunStatus(capabilities.run_id));
		FLOWUI_CHECK(status.find("status")->string_or() == "stopped");
	}
	std::printf("H03PASS Q08.configured-workers-%s\n",
				failPublication ? "publication-error" : "normal");
}
} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("Q08.actual-agentic-transport-and-writer-shutdown",
			   [] { configuredWorkersQuiesce(false); });
	runner.run("F08.publication-error-is-not-a-lifetime-failure",
			   [] { configuredWorkersQuiesce(true); });
	return runner.finish();
}
