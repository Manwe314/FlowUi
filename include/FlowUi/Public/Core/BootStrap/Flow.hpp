/** @file
 * @brief Convenience include for the public application, managers, typed elements, and enabled optional APIs.
 */
#pragma once

#include "FlowUi/Public/Core/Service/resources/Resources.hpp"

#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include "FlowUi/Public/Core/Service/graphics/Color.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/RendererBuildInfo.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devSystems.hpp"
#endif
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include "FlowUi/Public/Core/Service/managers/FontManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ThemeManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ElementManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementSet.hpp"
#include "FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp"
#include "FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ShortcutManager.hpp"
#include "FlowUi/Public/Contracts/elementSystem/ElementContexts.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"
#include "FlowUi/Public/Providers/elementSystem/standard/Button.hpp"
#if FLOWUI_CONFIG_ICON_MANAGER
#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"
#endif
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "FlowUi/Public/Core/Service/windows/ManagedElementWindows.hpp"
#include "clay.h"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#if FLOWUI_CONFIG_FSELI
#include "FSEL.hpp"
#endif
