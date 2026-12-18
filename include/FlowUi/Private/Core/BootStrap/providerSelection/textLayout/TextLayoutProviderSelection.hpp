#pragma once

#include "FlowUi/Private/Contracts/textLayout/TextLayoutServiceConcept.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_PROVIDER_TEXT_LAYOUT_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_TEXT_LAYOUT_HEADER
#else
#include "FlowUi/Private/Providers/textLayout/basic/BasicTextLayoutProvider.hpp"
#endif

namespace FlowUi::detail::text {
#if FLOWUI_CONFIG_PROVIDER_TEXT_LAYOUT_CUSTOM
using ActiveTextLayoutProvider = FLOWUI_CONFIG_PROVIDER_TEXT_LAYOUT_TYPE;
#else
using ActiveTextLayoutProvider = BasicTextLayoutProvider;
#endif

static_assert(TextLayoutServiceConcept<ActiveTextLayoutProvider>,
			  "Selected text provider must satisfy TextLayoutServiceConcept revision 1.");
} // namespace FlowUi::detail::text
