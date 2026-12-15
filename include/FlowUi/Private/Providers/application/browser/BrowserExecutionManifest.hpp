#pragma once

#include "FlowUi/Private/Contracts/application/ExecutionManifestConcept.hpp"
#include "FlowUi/Private/Providers/application/browser/BrowserOrchestrator.hpp"
#include "FlowUi/Public/Providers/application/browser/BrowserExecutionOptions.hpp"

namespace FlowUi::detail {

/** Use the page event loop for maintenance and animation frames. */
struct BrowserExecutionManifest final {
	using Options = BrowserExecutionOptions;
	using Driver = BrowserOrchestrator;
	static constexpr ExecutionMode mode = ExecutionMode::CallbackDriven;
	static constexpr std::uint32_t contractRevision = executionContractRevision;

	/** Browser scheduling has no configurable options. Host registration is checked at handoff. */
	[[nodiscard]] static Status validate(const Options&) noexcept { return {}; }
};

} // namespace FlowUi::detail
