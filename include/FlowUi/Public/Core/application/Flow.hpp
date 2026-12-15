/** @file
 * @brief Convenience include for the public application, managers, typed elements, and enabled optional APIs.
 */
#pragma once

#include "FlowUi/Public/Core/resources/Resources.hpp"

#include "FlowUi/Public/Core/application/Run.hpp"
#include "FlowUi/Public/Core/graphics/Color.hpp"
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/application/RendererBuildInfo.hpp"
#include "FlowUi/Public/Core/identificationTypes/ElementID.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devSystems.hpp"
#endif
#include "FlowUi/Public/Core/identificationTypes/ResourceKey.hpp"
#include "FlowUi/Public/Core/managers/FontManager.hpp"
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/managers/ThemeManager.hpp"
#include "FlowUi/Public/Core/managers/ElementManager.hpp"
#include "FlowUi/Public/Core/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/managers/types/ActionTypes.hpp"
#include "FlowUi/Public/Core/elementSystem/ElementSet.hpp"
#include "FlowUi/Public/Core/managers/InputFieldManager.hpp"
#include "FlowUi/Public/Core/managers/PopupManager.hpp"
#include "FlowUi/Public/Core/managers/ShortcutManager.hpp"
#include "FlowUi/Public/Contracts/elementSystem/ElementContexts.hpp"
#include "FlowUi/Public/Core/elementSystem/ElementBuilder.hpp"
#include "FlowUi/Public/Providers/elementSystem/standard/Button.hpp"
#if FLOWUI_INCLUDE_ICON_MANAGER
#include "FlowUi/Public/Core/managers/IconManager.hpp"
#endif
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "FlowUi/Public/Core/application/ManagedElementWindows.hpp"
#include "clay.h"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"
#if COMPILE_FSELI
#include "FSEL.hpp"
#endif
