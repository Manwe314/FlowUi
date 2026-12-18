#pragma once

#include "FlowUi/Private/Contracts/application/BootstrapContract.hpp"
#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"
#include "PublicFixture.hpp"
#include "recording/RecordingLifecycleTrace.hpp"
#include "recording/RecordingRendererService.hpp"

#include <algorithm>
#include <array>
#include <span>
#include <utility>

namespace FlowUi::test::runtime {
namespace recording = FlowUi::test::recording_resources;

template <class Value>
[[nodiscard]] inline Value require(Result<Value> result) {
	if (!result) {
		const auto message = result.error().message();
		std::fprintf(stderr, "%.*s (%u)\n", static_cast<int>(message.size()), message.data(),
					 static_cast<unsigned>(result.error().site));
	}
	FLOWUI_RUNTIME_CHECK(result);
	return std::move(*result);
}

[[nodiscard]] inline AppConfig configuration() {
	AppConfig config;
	config.window.width = 320;
	config.window.height = 200;
	config.renderer.enableValidation = false;
	config.prefer_baked_capacities = false;
	config.errors.observer.mode = ErrorReportingMode::SinkOnly;
	return config;
}

[[nodiscard]] inline detail::OwnedLaunch makeLaunch(AppConfig config, detail::WindowBuild build,
													detail::AppSetup setup = {}) {
	return {.admission = require(detail::reserveManagedLaunch()),
			.config = std::move(config),
			.initialBuild = std::move(build),
			.setup = std::move(setup)};
}

[[nodiscard]] inline Status stopFromSetup(AppService& app) {
	return app.requestStop();
}
[[nodiscard]] inline Status draw(AppService& app, UiManager& ui) {
	buildFixture(app, ui);
	return {};
}

struct LifecycleTrace {
	std::array<recording::LifecycleEvent, 256> events{};
	std::size_t count = 0;

	LifecycleTrace() {
		FLOWUI_RUNTIME_CHECK(!recording::lifecycleEventSink.record);
		recording::lifecycleEventSink = {
			this, [](void* context, const recording::LifecycleEvent& event) noexcept {
				auto& trace = *static_cast<LifecycleTrace*>(context);
				FLOWUI_RUNTIME_CHECK(trace.count < trace.events.size());
				trace.events[trace.count++] = event;
			}};
	}
	~LifecycleTrace() { recording::lifecycleEventSink = {}; }

	[[nodiscard]] inline std::size_t index(recording::LifecycleEventKind kind,
										   WindowId window = InvalidWindowId) const noexcept {
		const auto range = std::span(events).first(count);
		const auto found = std::ranges::find_if(range, [kind, window](const auto& event) {
			return event.kind == kind && (window == InvalidWindowId || window == event.window);
		});
		return static_cast<std::size_t>(found - range.begin());
	}
};

} // namespace FlowUi::test::runtime
