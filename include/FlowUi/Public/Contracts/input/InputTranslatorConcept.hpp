#pragma once

#include "FlowUi/Public/Contracts/input/InputSink.hpp"
#include "FlowUi/Public/Contracts/input/InputTranslatorContext.hpp"
#include <concepts>
#include <type_traits>

namespace FlowUi {

/** @brief Integrate a polling input device with InputTranslatorPack.
 *
 * initialize() must release its own partial acquisitions on failure. poll()
 * samples devices and emits events to the borrowed sink. resetTarget() cancels
 * external capture for one suspended or removed target. shutdown() must stop
 * all producers before the sink expires.
 * @see example/input/DeterministicFootpad.hpp
 */
template <class Translator>
concept InputTranslatorConcept =
	std::is_nothrow_default_constructible_v<Translator> &&
	std::is_nothrow_destructible_v<Translator> &&
	requires(Translator& translator, const InputTranslatorContext& context, InputSink& sink,
			 WindowId window) {
		{ translator.initialize(context) } -> std::same_as<Status>;
		{ translator.poll(context, sink) } -> std::same_as<Status>;
		{ translator.resetTarget(window, sink) } noexcept -> std::same_as<void>;
		{ translator.shutdown() } noexcept -> std::same_as<void>;
	};

} // namespace FlowUi
