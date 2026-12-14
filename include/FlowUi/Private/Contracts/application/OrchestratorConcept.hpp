#pragma once

#include <concepts>

#include "FlowUi/Private/Contracts/application/BootstrapContract.hpp"

namespace FlowUi::detail {

/** Require one exact ownership handoff into a driver of the concrete Core runtime. */
template <class Driver>
concept OrchestratorConcept = requires {
	requires std::same_as<typename Driver::Runtime, AppRuntime>;
	requires std::same_as<decltype(&Driver::drive),
						  RunResult (*)(std::unique_ptr<AppRuntime>) noexcept>;
};

} // namespace FlowUi::detail
