#pragma once

/**
 * @namespace FlowUi::FSEL
 * @ingroup flowui_fsel
 * @brief Standard FlowUi elements, parameter models and shared theme settings.
 */

/**
 * @file FSEL.hpp
 * @ingroup flowui_fsel
 * @brief Include the optional Flow Standard Element Library.
 *
 * When FLOWUI_CONFIG_FSELI is enabled, startup registers and activates the
 * "default" FSELTheme. Register a custom variant only to change these defaults.
 * Pass a definition tag such as FlowUi::FSEL::kButton to UiManager::createElement().
 * The builder owns its parameter draft. Keep borrowed models, text and spans
 * inside the draft alive through rendering.
 */

#include "FSEL/Theme.hpp"
#include "FSEL/Box.hpp"
#include "FSEL/Button.hpp"
#include "FSEL/Checkbox.hpp"
#include "FSEL/ComboBox.hpp"
#include "FSEL/DragValue.hpp"
#include "FSEL/Label.hpp"
#include "FSEL/NumberInput.hpp"
#include "FSEL/Numeric.hpp"
#include "FSEL/PopupSurface.hpp"
#include "FSEL/ProgressBar.hpp"
#include "FSEL/RadioChoice.hpp"
#include "FSEL/SelectableSurface.hpp"
#include "FSEL/Slider.hpp"
#include "FSEL/Spacer.hpp"
#include "FSEL/SplitterHandle.hpp"
#include "FSEL/Switch.hpp"
#include "FSEL/StandardIcons.hpp"
#include "FSEL/TextArea.hpp"
#include "FSEL/TextInput.hpp"
