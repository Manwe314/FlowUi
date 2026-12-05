#pragma once

#include "FlowUi/Private/Contracts/storage/StorageSystemValidation.hpp"
#include "FlowUi/Public/Core/configuration/RendererConfig.hpp"
#include "FlowUi/Public/Core/errorManagement/Error.hpp"

namespace FlowUi::detail::storage {

/** Reject growth configuration unsupported by the selected implementation. */
template <StorageSystemConcept Storage>
[[nodiscard]] Status validateStorageConfiguration(const StorageConfig& config) noexcept {
	if (config.framesInFlight == 0 || config.framesInFlight > maximumRendererFramesInFlight)
		return unexpectedError(
			makeError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageInitialize));
	if constexpr (!storageSupportsCapability<Storage>(StorageCapability::RuntimeGrowth)) {
		if (config.allowRuntimeGrowth || config.allowPersistentGrowth ||
			config.allowTransientGrowth) {
			return unexpectedError(
				makeError(ErrorCode::StorageConfigurationInvalid, ErrorSite::StorageInitialize));
		}
	}
	return {};
}

} // namespace FlowUi::detail::storage
