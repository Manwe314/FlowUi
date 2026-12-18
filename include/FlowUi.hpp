/** @file
 * @brief Entry point for managed launch, resource lookup and element identities.
 *
 * Include FlowUi/Public/Core/BootStrap/Flow.hpp for the wider set of managers,
 * element helpers and optional APIs selected when building the library.
 */
#pragma once

#include "FlowUi/Public/Core/Service/resources/Resources.hpp"

/**
 * @defgroup flowui_app Managed application
 * @brief Start with run(), inspect RunResult and use AppService in callbacks.
 *
 * A callback-driven host continues to deliver turns after launch. Use the
 * RunSession returned on acceptance to request an orderly stop.
 */

/**
 * @defgroup flowui_config Config Structs
 * @brief Public configuration and shared value structs.
 */

/**
 * @defgroup flowui_element_system Element System
 * @brief Public typed element authoring API.
 */

/**
 * @defgroup flowui_fsel Flow Standard Element Library
 * @brief Optional standard reusable FlowUi elements and their shared theme.
 */

/**
 * @defgroup flowui_action_manager Action Manager
 * @brief Semantic app actions and transient UI action recipes.
 */

/**
 * @defgroup flowui_font_manager Font Manager
 * @brief Public font loading and lookup API.
 */

/**
 * @defgroup flowui_font_resources Font metrics and atlas publications
 * @ingroup flowui_font_manager
 * @brief Inspect glyph metrics, face data and the current atlas binding.
 */

/**
 * @defgroup flowui_image_manager Image Manager
 * @brief Public image loading and texture lookup API.
 */

/**
 * @defgroup flowui_icon_manager Icon Manager
 * @brief Public SVG icon registration and texture lookup API.
 */

/**
 * @defgroup flowui_input_field_manager Input Field Manager
 * @brief Public text input field API.
 */

/**
 * @defgroup flowui_popup_manager Popup Manager
 * @brief Request, measure and dismiss popups in the current window.
 */

/**
 * @defgroup flowui_shortcut_manager Shortcut Manager
 * @brief Public keyboard shortcut registration and dispatch API.
 */

/**
 * @defgroup flowui_ui_manager UI Manager
 * @brief Public Clay/FlowUi bridge and frame UI API.
 */

/**
 * @defgroup flowui_viewport_manager ViewPort Manager
 * @brief Public offscreen viewport rendering API.
 */

#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
