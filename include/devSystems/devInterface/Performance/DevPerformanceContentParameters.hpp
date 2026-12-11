#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#if FLOW_UI_DEV_MODE

#include "FlowUi/Public/Core/application/AppService.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp"

namespace FlowUi::devSystems::interface_elements {

struct DevPerformanceContentParameters {
	AppService* app = nullptr;
	DevInterfaceState* interfaceState = nullptr;
	Clay_ElementId column_clip{};
};

} // namespace FlowUi::devSystems::interface_elements

#endif
