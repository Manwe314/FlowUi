#pragma once

#include "FlowUi/Private/Contracts/application/ExecutionManifestConcept.hpp"
#include "FlowUi/Private/Providers/application/native/NativeOrchestrator.hpp"
#include "FlowUi/Public/Providers/application/native/NativeExecutionOptions.hpp"

namespace FlowUi::detail {

/** Blocking owner-thread execution with no host registration. */
struct NativeExecutionManifest final {
	using Options = NativeExecutionOptions;
	using Driver = NativeOrchestrator;
	static constexpr ExecutionMode mode = ExecutionMode::Blocking;
	static constexpr std::uint32_t contractRevision = executionContractRevision;

	[[nodiscard]] static Status validate(const Options&) noexcept { return {}; }
};

} // namespace FlowUi::detail
