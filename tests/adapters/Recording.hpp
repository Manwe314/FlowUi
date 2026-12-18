#pragma once
#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "recording/RecordingPlatformProvider.hpp"
#include "recording/RecordingRendererService.hpp"

namespace verification::editor {
using namespace FlowUi;
using Access = FlowUi::detail::RuntimeTestAccess;

/** Deliver through the recording platform queue before normal input translation. */
struct Input {
	AppService& app;

	[[nodiscard]] auto& host(WindowId window) const {
		return Access::record(Access::runtime(app), window)->platformState;
	}
	[[nodiscard]] bool send(InputEvent event) const {
		return host(app.mainWindowId()).queueInputForTest(std::move(event)).has_value();
	}
	[[nodiscard]] bool click(int horizontal, int vertical, unsigned button = 1) const {
		if (!move(horizontal, vertical))
			return false;
		if (button == 4 || button == 5)
			return send(ScrollInputEvent{.y = button == 4 ? 1.f : -1.f});
		return send(PointerButtonEvent{.pressed = true}) &&
			   send(PointerButtonEvent{.pressed = false});
	}
	[[nodiscard]] bool move(int horizontal, int vertical) const {
		return send(PointerMoveEvent{.x = float(horizontal), .y = float(vertical)});
	}
	[[nodiscard]] bool selectAll() const {
		return send(KeyEvent{.key = Key::LeftControl, .pressed = true, .modifiers = 1}) &&
			   send(KeyEvent{.key = Key::A, .pressed = true, .modifiers = 1});
	}
	[[nodiscard]] bool releaseKeys() const {
		return send(KeyEvent{.key = Key::A, .pressed = false, .modifiers = 1}) &&
			   send(KeyEvent{.key = Key::LeftControl, .pressed = false});
	}
	[[nodiscard]] bool typeTitle() const {
		for (char32_t letter : std::u32string_view(U"Zulu"))
			if (!send(TextInputEvent{.codepoint = letter}))
				return false;
		return true;
	}
};

/** Drain submitted work between owner turns, including after a stop request. */
[[nodiscard]] inline Status runHost(AppConfig config, FlowUi::detail::WindowBuild build,
									FlowUi::detail::AppSetup setup,
									const bool* holdCompletions = nullptr) {
	using namespace FlowUi::detail;
	auto admission = reserveManagedLaunch();
	if (!admission)
		return unexpectedError(admission.error());
	OwnedLaunch launch{.admission = std::move(*admission),
					   .config = std::move(config),
					   .initialBuild = std::move(build),
					   .setup = std::move(setup)};
	auto runtime = prepare(std::move(launch));
	if (!runtime)
		return unexpectedError(runtime.error());
	auto& owner = **runtime;
	if (auto bound = owner.bindOwnerThread(); !bound)
		return bound;
	for (unsigned turn = 0; turn < 512; ++turn) {
		auto progress = owner.advance(FrameOpportunity::Available);
		if (auto* status = std::get_if<Status>(&progress))
			return *status;
		if (Access::hasState(owner) && (!holdCompletions || !*holdCompletions)) {
			Access::renderer(owner).advanceCompletions();
			Access::expireFrameRetry(owner, Access::service(owner).mainWindowId());
		}
	}
	return unexpectedError(
		makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppFrameDispatch));
}
} // namespace verification::editor
