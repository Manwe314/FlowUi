#pragma once

#include "FlowUi/Private/Contracts/application/OrchestratorConcept.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/ExecutionOptions.hpp"
#include <cstdint>
#include <type_traits>

namespace FlowUi::detail {

enum class ExecutionMode : std::uint8_t { Blocking, CallbackDriven };
inline constexpr std::uint32_t executionContractRevision = 1u;

/** Require a constant execution policy and an exact checked handoff to the selected driver. */
template <class Manifest>
concept ExecutionManifestConcept = requires {
	requires std::same_as<typename Manifest::Options, ExecutionOptions>;
	requires OrchestratorConcept<typename Manifest::Driver>;
	requires std::same_as<decltype(Manifest::mode), const ExecutionMode>;
	typename std::integral_constant<ExecutionMode, Manifest::mode>;
	requires Manifest::mode == ExecutionMode::Blocking ||
					 Manifest::mode == ExecutionMode::CallbackDriven;
	requires std::same_as<decltype(Manifest::contractRevision), const std::uint32_t>;
	typename std::integral_constant<std::uint32_t, Manifest::contractRevision>;
	requires Manifest::contractRevision == executionContractRevision;
	requires std::same_as<decltype(&Manifest::validate),
						  Status (*)(const typename Manifest::Options&) noexcept>;
};

} // namespace FlowUi::detail
