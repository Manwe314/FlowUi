#pragma once

#include "FlowUi/Private/Contracts/application/ExecutionManifestConcept.hpp"
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include FLOWUI_CONFIG_EXECUTION_MANIFEST_HEADER

namespace FlowUi::detail {

using ActiveExecutionManifest = FLOWUI_CONFIG_EXECUTION_MANIFEST_TYPE;
static_assert(ExecutionManifestConcept<ActiveExecutionManifest>,
			  "Execution manifest requires selected options, exact validation, mode, revision and "
			  "owning driver.");
static_assert(ActiveExecutionManifest::mode == ExecutionMode::FLOWUI_CONFIG_EXECUTION_MODE,
			  "Execution manifest mode disagrees with the registered package.");
using ActiveOrchestrator = ActiveExecutionManifest::Driver;
static_assert(OrchestratorConcept<ActiveOrchestrator>);

} // namespace FlowUi::detail
