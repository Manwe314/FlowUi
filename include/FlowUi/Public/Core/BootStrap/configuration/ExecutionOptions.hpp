#pragma once

#include <concepts>
#include <type_traits>
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include FLOWUI_CONFIG_PROVIDER_EXECUTION_OPTIONS_HEADER

namespace FlowUi {

/** @addtogroup flowui_config
 * @{
 */
/** Owned scheduling options selected by the installed execution package. */
using ExecutionOptions = FLOWUI_CONFIG_PROVIDER_EXECUTION_OPTIONS_TYPE;
static_assert(std::default_initializable<ExecutionOptions> &&
			  std::copy_constructible<ExecutionOptions> &&
			  std::is_nothrow_move_constructible_v<ExecutionOptions> &&
			  std::is_nothrow_destructible_v<ExecutionOptions>);
/** @} */

} // namespace FlowUi
