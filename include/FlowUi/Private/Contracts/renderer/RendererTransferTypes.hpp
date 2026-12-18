#pragma once

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorValue.hpp"

namespace FlowUi::detail::renderer {

/** Native acceptance is distinct from completion and from a proven rejection. */
enum class TransferExecutionState : std::uint8_t { RejectedNoWork, Completed, Uncertain };

/** Execution evidence returned by the single selected renderer submission authority. */
struct TransferExecutionResult {
	FlowUiError error{};
	TransferExecutionState state = TransferExecutionState::RejectedNoWork;
};

/** Borrowed execution endpoint; storage retains preparation and all resource interests. */
struct TransferExecutor {
	void* context = nullptr;
	TransferExecutionResult (*execute)(void*, ActiveGraphicsTypes::TransferPayload&,
									   storage::SubmissionToken) noexcept = nullptr;

	/** Whether the owning renderer has supplied its execution authority. */
	[[nodiscard]] explicit operator bool() const noexcept { return execute != nullptr; }
};

} // namespace FlowUi::detail::renderer
