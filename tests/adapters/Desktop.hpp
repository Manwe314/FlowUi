#pragma once
#include "FlowUi/Public/Core/BootStrap/Run.hpp"

namespace verification::editor {
using namespace FlowUi;

/** Operate only on a focused, uniquely named editor in the isolated test display. */
struct Input {
	AppService& app;
	[[nodiscard]] bool click(int horizontal, int vertical, unsigned button = 1) const;
	[[nodiscard]] bool selectAll() const;
	[[nodiscard]] bool releaseKeys() const;
	[[nodiscard]] bool typeTitle() const;
};

[[nodiscard]] bool desktopAvailable() noexcept;

/** Use only the exported blocking application surface, including in an installed SDK. */
[[nodiscard]] inline Status runHost(const AppConfig& config, auto build, auto setup) {
	auto result = run(config, build, setup);
	if (auto* completed = std::get_if<RunCompleted>(&result))
		return completed->terminalStatus;
	if (auto* rejected = std::get_if<RunRejected>(&result))
		return unexpectedError(rejected->error);
	return unexpectedError(
		makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppFrameDispatch));
}
} // namespace verification::editor
