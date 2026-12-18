#pragma once

#include <optional>

#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"

namespace FlowUi::FSEL::detail::pointer {

/** Disabled controls shield the row behind them without starting a gesture. */
inline constexpr PointerPolicy blocked{
	.hover = PointerResponse::Block,
	.primary = PointerResponse::Block,
};

/** A field's editable content handles presses. Its border still shields the parent. */
inline constexpr PointerPolicy fieldFrame{
	.hover = PointerResponse::Consume,
	.primary = PointerResponse::Block,
};

/** A subcontrol owns the click while the field's hover hook chooses the cursor. */
inline constexpr PointerPolicy fieldPart{
	.hover = PointerResponse::PassThrough,
	.primary = PointerResponse::Consume,
};

/** A delayed release callback can arrive one build after the physical button went up. */
template <typename Identity>
[[nodiscard]] bool captured(const InteractionSnapshot& interaction, Identity id) noexcept {
	return !interaction.isReleased(id) && (interaction.isPressed(id) || interaction.isHeld(id));
}

template <typename Identity>
void reconcilePress(const InteractionSnapshot& interaction, Identity id, bool buttonDown,
					bool& armed, bool& mouseUpObserved) noexcept {
	armed = armed && captured(interaction, id);
	mouseUpObserved = armed && !buttonDown;
}

/** Match drag coordinates to the same snapshot used to dispatch the press hook. */
template <typename Context>
[[nodiscard]] Clay_Vector2 pressPosition(const Context& context) noexcept {
	const auto& previous = context.uiManager.getPreviousFrameInput();
	return context.previousInteraction.positionsFor(FlowIDToClayID(context.id))
		.press.value_or(Clay_Vector2{previous.mouseX, previous.mouseY});
}

struct DragSample {
	Clay_Vector2 position;
	bool released;
};

/** Only the previous owner can finish a drag outside its bounds. */
template <typename Context>
[[nodiscard]] std::optional<DragSample> dragSample(const Context& context) noexcept {
	const auto& interaction = context.previousInteraction;
	const auto& previous = context.uiManager.getPreviousFrameInput();
	const Clay_Vector2 position{previous.mouseX, previous.mouseY};
	const auto coordinates = interaction.positionsFor(FlowIDToClayID(context.id));
	if (interaction.isReleased(context.id) || coordinates.release) {
		return DragSample{coordinates.release.value_or(position), true};
	}
	if (!interaction.isPressed(context.id) && !interaction.isHeld(context.id))
		return std::nullopt;
	return DragSample{position, false};
}

} // namespace FlowUi::FSEL::detail::pointer
