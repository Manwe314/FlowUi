#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp"

namespace FlowUi::devSystems::interface_elements {

struct DevDiagnosticsContentParameters {
	AppService* app = nullptr;
	DevInterfaceState* interfaceState = nullptr;
};

} // namespace FlowUi::devSystems::interface_elements

#endif
