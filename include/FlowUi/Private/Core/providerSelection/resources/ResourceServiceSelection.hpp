#pragma once
#include "FlowUi/Private/Contracts/resources/ResourceServiceConcept.hpp"

#if defined(FLOWUI_RESOURCE_SERVICE_HEADER)
#include FLOWUI_RESOURCE_SERVICE_HEADER
#else
#include "FlowUi/Private/Providers/resources/native/NativeResourceService.hpp"
#endif

namespace FlowUi::detail {

#if defined(FLOWUI_RESOURCE_SERVICE_HEADER)
using ActiveResourceService = FLOWUI_RESOURCE_SERVICE_TYPE;
#else
using ActiveResourceService = NativeResourceService;
#endif
static_assert(ResourceServiceConcept<ActiveResourceService>,
			  "Selected resource service must satisfy ResourceServiceConcept revision 1.");

} // namespace FlowUi::detail
