#pragma once

/** @file
 * @brief Public AgenticAdapters declarations for optional development services.
 */
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticSnapshot.hpp"
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevErrorReporting.hpp"
#include "devSystems/devMonitoringAndReporting/reporting/DevMemoryReporting.hpp"
namespace FlowUi {
class AppService;
class ThemeManager;
}
namespace FlowUi::devSystems {
class DevMonitoringAndReporting;
class DevTooling;
} // namespace FlowUi::devSystems
namespace FlowUi::devSystems::tooling {
struct DevTreeSnapshot;
}
namespace FlowUi::devSystems::interface_elements {
struct MemoryDataset;
}
namespace FlowUi::devSystems::agentic {
/** @brief Baseline counters from the same producer generations, captured before measurement. */
struct AgenticProducerBaseline {
	/** @brief Error-reporting baseline captured before the measurement interval. */
	DevErrorReportingStatus diagnostics;
	/** @brief Producer generation and loss baseline used to scope error evidence. */
	DevErrorProducerScope error_producers;
	/**
	 * @brief Memory reporting counters captured before measurement, from the same producer
	 * generation.
	 */
	MemoryReportingStatus memory;
};
/**
 * @brief Owns the live memory read and reporting policy at the measurement cutoff.
 *
 * The read survives later reporting changes. materialize_reporting() may move it into the capture,
 * so finish inspecting it before passing the checkpoint to that operation.
 */
struct AgenticMemoryCheckpoint {
	/**
	 * Live inputs without retained history. Disabled monitoring supplies only status. Missing
	 * samples indicate unavailable evidence and cannot be interpreted as measured zeros.
	 */
	MemoryLiveRead live;
	/**
	 * Copy of the reporting policy paired with the read, including retention and sampling limits.
	 */
	MemoryReportingConfig config;
};
/**
 * @brief Copy bounded timing, memory and diagnostic evidence relative to baseline into the owned
 * snapshot.
 *
 * An optional memory_checkpoint supplies the cutoff policy and live inputs. The operation may
 * consume its live read. With a null checkpoint it queries current reporting state.
 */
[[nodiscard]] Status materialize_reporting(AgenticCaptureSnapshot& snapshot,
										   DevMonitoringAndReporting& monitoring,
										   const AgenticProducerBaseline& baseline,
										   interface_elements::MemoryDataset* memory_dataset = nullptr,
										   [[maybe_unused]] const AppService* application = nullptr,
										   AgenticMemoryCheckpoint* memory_checkpoint = nullptr) noexcept;
/**
 * @brief Copy registered tooling and theme evidence into an owned snapshot before asynchronous
 * publication.
 */
[[nodiscard]] Status materialize_tooling(AgenticCaptureSnapshot& snapshot, DevTooling& tooling,
										 ThemeManager& themes) noexcept;
/** @brief Retain one exact selected-frame theme/schema revision before scenario cleanup mutates it. */
[[nodiscard]] Status materialize_theme_revision(AgenticCaptureSnapshot& snapshot,
												DevTooling& tooling, ThemeManager& themes) noexcept;
/**
 * @brief Encode an owned completed UI tree within maximum_bytes; include_text controls copied
 * text disclosure.
 */
[[nodiscard]] Result<Json> materialize_tree(const tooling::DevTreeSnapshot& tree,
											std::string_view run_id, bool include_text,
											std::uint64_t maximum_bytes) noexcept;
} // namespace FlowUi::devSystems::agentic
#endif
