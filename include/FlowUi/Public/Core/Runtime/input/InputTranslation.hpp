#pragma once

/** @file
 * @brief Provider-independent events, sink and translator pack for input device authors.
 * See example/input/DeterministicFootpad.hpp for acquisition, polling, reset and shutdown.
 */
#include "FlowUi/Public/Contracts/input/InputEvents.hpp"
#include "FlowUi/Public/Contracts/input/InputSink.hpp"
#include "FlowUi/Public/Contracts/input/InputTranslatorConcept.hpp"
#include "FlowUi/Public/Contracts/input/InputTranslatorContext.hpp"
#include "FlowUi/Public/Core/Runtime/input/InputTranslatorPack.hpp"
#include "FlowUi/Public/Contracts/input/Key.hpp"
