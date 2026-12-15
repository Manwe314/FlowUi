#pragma once

#include "FlowUi/Private/Contracts/application/OrchestratorConcept.hpp"

namespace FlowUi::detail {

/** Own a single callback-driven application on the browser main thread. */
class BrowserOrchestrator final {
public:
	using Runtime = AppRuntime;

	/** Accept the cold runtime once the page has queued its first maintenance turn. */
	[[nodiscard]] static RunResult drive(std::unique_ptr<Runtime> runtime) noexcept;
};

static_assert(OrchestratorConcept<BrowserOrchestrator>);

} // namespace FlowUi::detail
