#pragma once

#include "FlowUi/Private/Contracts/application/OrchestratorConcept.hpp"

namespace FlowUi::detail {

/** Drive a native application until Core certifies retirement. */
class NativeOrchestrator final {
public:
	using Runtime = AppRuntime;

	[[nodiscard]] static RunResult drive(std::unique_ptr<Runtime> runtime) noexcept;
};

static_assert(OrchestratorConcept<NativeOrchestrator>);

} // namespace FlowUi::detail
