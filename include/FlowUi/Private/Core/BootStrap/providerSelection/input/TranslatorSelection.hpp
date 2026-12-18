#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Runtime/input/InputTranslatorPack.hpp"
#if FLOWUI_CONFIG_PROVIDER_TRANSLATORS_CUSTOM
#include FLOWUI_CONFIG_PROVIDER_TRANSLATORS_HEADER
#endif

namespace FlowUi::detail::input {
#if FLOWUI_CONFIG_PROVIDER_TRANSLATORS_CUSTOM
using AdditionalInputTranslators = FLOWUI_CONFIG_PROVIDER_TRANSLATORS_TYPE;
#else
using AdditionalInputTranslators = InputTranslatorPack<>;
#endif
static_assert(IsInputTranslatorPack<AdditionalInputTranslators>::value,
			  "FLOWUI_PROVIDER_TRANSLATORS_TYPE must be a FlowUi::InputTranslatorPack of valid "
			  "translators");
} // namespace FlowUi::detail::input
