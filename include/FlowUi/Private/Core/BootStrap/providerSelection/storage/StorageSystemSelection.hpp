#pragma once

#include "FlowUi/Private/Contracts/storage/StorageSystemValidation.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_PROVIDER_STORAGE_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_STORAGE_HEADER
#else
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#endif

namespace FlowUi::detail::storage {

#if FLOWUI_CONFIG_PROVIDER_STORAGE_CUSTOM
using ActiveStorageSystem = FLOWUI_CONFIG_PROVIDER_STORAGE_TYPE;
#else
using ActiveStorageSystem = FlowStorageSystem;
#endif

static_assert(validateStorageSystem<ActiveStorageSystem>());

/** Operation bits in the storage ABI policy word for this contract revision. */
template <class Storage>
[[nodiscard]] consteval std::uint32_t storageOperationPolicy() noexcept {
	return (std::uint32_t{Storage::mayDeferTerminalQuiescence} << 0u);
}
static_assert(storageOperationPolicy<ActiveStorageSystem>() == FLOWUI_CONFIG_PROVIDER_STORAGE_POLICY,
			  "Selected storage operation policy disagrees with its CMake registration.");

} // namespace FlowUi::detail::storage
