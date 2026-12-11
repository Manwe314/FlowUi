#pragma once

#include "FlowUi/Private/Providers/application/native/NativeOrchestrator.hpp"
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

namespace FlowUi::detail {

static_assert(FLOWUI_CONFIG_NATIVE_ORCHESTRATOR == 1);
using ActiveOrchestrator = NativeOrchestrator;
static_assert(OrchestratorConcept<ActiveOrchestrator>);

} // namespace FlowUi::detail
