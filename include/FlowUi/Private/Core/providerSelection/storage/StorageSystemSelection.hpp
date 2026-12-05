#pragma once

#include "FlowUi/Private/Contracts/storage/StorageSystemValidation.hpp"
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_CUSTOM_STORAGE_SYSTEM
#include FLOWUI_CONFIG_STORAGE_SYSTEM_HEADER
#else
#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"
#endif

namespace FlowUi::detail::storage {

#if FLOWUI_CONFIG_CUSTOM_STORAGE_SYSTEM
using ActiveStorageSystem = FLOWUI_CONFIG_STORAGE_SYSTEM_TYPE;
#else
using ActiveStorageSystem = FlowStorageSystem;
#endif

static_assert(validateStorageSystem<ActiveStorageSystem>());

} // namespace FlowUi::detail::storage
