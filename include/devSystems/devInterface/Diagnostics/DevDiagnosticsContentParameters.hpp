#pragma once

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"

#if FLOW_UI_DEV_MODE

#include "FlowUi/Public/Core/application/AppService.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp"

namespace FlowUi::devSystems::interface_elements {

struct DevDiagnosticsContentParameters {
	AppService* app = nullptr;
	DevInterfaceState* interfaceState = nullptr;
};

} // namespace FlowUi::devSystems::interface_elements

#endif
