#pragma once

/** @file
 * @brief Public AgenticProvenance declarations for optional development services.
 */
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticSnapshot.hpp"

namespace FlowUi {
class AppService;
struct ResourceConfig;
namespace devSystems {
class DevMonitoringAndReporting;
class DevTooling;
} // namespace devSystems
} // namespace FlowUi
namespace FlowUi::devSystems::agentic {
/** @brief Gather bounded provenance before measurement admission. Reads executable and resource files
 * using the application's exact resource policy, owns reflected values, and releases every lease
 * before returning. Unavailable facts remain unknown with explicit scope/limitations.
 * On Linux the service prepares its loaded-process executable identity before publishing IPC
 * readiness and retains one successful identity for its run;
 * resource hashes and per-capture settings are freshly collected. The byte budget
 * still applies to the full executable size. */
[[nodiscard]] Status complete_provenance(AgenticCaptureSnapshot& snapshot, AppService& application,
										 DevMonitoringAndReporting& monitoring, DevTooling& tooling,
										 const ResourceConfig& resources) noexcept;
} // namespace FlowUi::devSystems::agentic
#endif
