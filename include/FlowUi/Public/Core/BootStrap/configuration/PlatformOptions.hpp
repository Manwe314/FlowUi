#pragma once

#include <concepts>
#include <type_traits>
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include FLOWUI_CONFIG_PROVIDER_PLATFORM_OPTIONS_HEADER

namespace FlowUi {

/** @addtogroup flowui_config
 * @{
 */
/** Owned host binding policy for the selected platform. Live targets are resolved at binding. */
using PlatformOptions = FLOWUI_CONFIG_PROVIDER_PLATFORM_OPTIONS_TYPE;
static_assert(std::default_initializable<PlatformOptions> &&
			  std::copy_constructible<PlatformOptions> &&
			  std::is_nothrow_move_constructible_v<PlatformOptions> &&
			  std::is_nothrow_destructible_v<PlatformOptions>);
/** @} */

} // namespace FlowUi
