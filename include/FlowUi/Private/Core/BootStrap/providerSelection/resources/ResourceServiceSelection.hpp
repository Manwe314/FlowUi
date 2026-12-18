#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Private/Contracts/resources/ResourceServiceConcept.hpp"

#if FLOWUI_CONFIG_RESOURCE_SERVICE_CUSTOM
#include FLOWUI_CONFIG_RESOURCE_SERVICE_HEADER
#else
#include "FlowUi/Private/Providers/resources/native/NativeResourceService.hpp"
#endif

namespace FlowUi::detail {

#if FLOWUI_CONFIG_RESOURCE_SERVICE_CUSTOM
using ActiveResourceService = FLOWUI_CONFIG_RESOURCE_SERVICE_TYPE;
#else
using ActiveResourceService = NativeResourceService;
#endif
static_assert(ResourceServiceConcept<ActiveResourceService>,
			  "Selected resource service must satisfy ResourceServiceConcept revision 1.");

} // namespace FlowUi::detail
