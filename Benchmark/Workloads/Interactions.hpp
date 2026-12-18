#pragma once
#include "FlowUi/Public/Core/Service/managers/ShortcutManager.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp"

namespace bench {
/** Two reversible gestures. Each cycle closes the popup or releases the chord. */
struct InteractionCycle {
	FlowUi::FlowElementID panel{.value = 0x48514f8a1001u};
	unsigned hits{}, index{}, focus{}, dismissals{};
	bool popup{};
	[[nodiscard]] bool offer(FlowUi::InputSink& sink, FlowUi::WindowId id,
							 unsigned action) const noexcept {
		using namespace FlowUi;
		if (!popup)
			return bool(sink.key(
				{.device = 678, .target = id, .key = Key::F6, .pressed = bool(action % 2)}));
		const auto phase = action % 8;
		if (phase == 0 || phase == 4 || phase == 3 || phase == 7)
			return true;
		const bool press = phase == 1 || phase == 5;
		const float position = phase <= 2 ? 21 : 350;
		return sink.pointerMove({.device = 678,
								 .target = id,
								 .kind = PointerKind::Virtual,
								 .x = position,
								 .y = position}) &&
			   sink.pointerButton({.device = 678,
								   .target = id,
								   .kind = PointerKind::Virtual,
								   .pressed = press,
								   .phase = press ? InputPhase::Begin : InputPhase::End});
	}
	[[nodiscard]] bool draw(FlowUi::UiManager& ui, unsigned amount, unsigned action) {
		using namespace FlowUi;
		auto& keys = ui.shortcuts();
		Clay_ElementDeclaration field{};
		field.layout.sizing = {CLAY_SIZING_FIXED(320), CLAY_SIZING_FIXED(420)};
		field.backgroundColor = {24, 36, 48, 255};
		const auto left = CLAY_ID("fieldA"), right = CLAY_ID("fieldB");
		CLAY(left, field) {
			ui.setPointerPolicy(left, {});
		}
		field.backgroundColor.r = 64;
		CLAY(right, field) {
			ui.setPointerPolicy(right, {});
		}
		if (!popup) {
			if (!action) {
				for (unsigned entry = 0; entry < amount; ++entry) {
					auto registered = keys.registerShortcut(
						{.key = keyCode(Key::F6)},
						entry % 2 ? ShortcutScope::FocusedElement : ShortcutScope::Global,
						static_cast<int>(entry), [this, entry](const ShortcutContext& context) {
							++hits;
							focus = context.focusedElementId.id;
							index = entry;
							return true;
						});
					if (!registered)
						return false;
				}
			}
			if (hits != (action + 1) / 2)
				return false;
			const auto focused = (action / 2) % 2 ? right : left;
			if (action % 2)
				return index == (amount == 1 ? 0 : amount - 1) && focus == focused.id;
			return bool(keys.setFocusedElement(focused));
		}
		auto& popups = ui.popups();
		const auto phase = action % 8;
		if (ui.getPreviousFramesInteraction().isPressed(right))
			return false;
		if (phase == 0 && !keys.setFocusedElement(left))
			return false;
		if (phase == 3) {
			if (!ui.getPreviousFramesInteraction().isReleased(CLAY_IDI("item", 0)))
				return false;
			++hits;
			popups.dismiss(panel);
			return true;
		}
		if (phase == 5) {
			if (!popups.consumeDismissed(panel) || popups.consumeDismissed(panel))
				return false;
			++dismissals;
			return bool(ui.frameStatus());
		}
		if (phase >= 6) {
			const auto current = keys.focusedElement();
			return current && current->id == left.id && hits == dismissals;
		}
		auto frame =
			popups.request(panel, {.anchor = PopupAnchor::position({20, 20}),
								   .firstFrame = PopupFirstFramePolicy::PlaceImmediately,
								   .expectedSize = Clay_Dimensions{140, float(amount * 3)},
								   .outsidePress = PopupOutsidePressPolicy::DismissAndConsume});
		if (!frame || !frame->visible)
			return false;
		const auto id = FlowIDToClayID(panel);
		const Clay_ElementId popupId{.id = id, .baseId = id};
		Clay_ElementDeclaration menu{};
		menu.layout.sizing = {CLAY_SIZING_FIXED(140), CLAY_SIZING_FIXED(float(amount * 3))};
		menu.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
		menu.floating = frame->floating;
		unsigned declared = 0;
		CLAY(popupId, menu) {
			for (unsigned item = 0; item < amount; ++item) {
				const auto recipient = CLAY_IDI("item", item);
				ui.setPointerPolicy(recipient, {});
				field.layout.sizing = {CLAY_SIZING_FIXED(140), CLAY_SIZING_FIXED(3)};
				field.backgroundColor = {float(80 + item), 100, 140, 255};
				CLAY(recipient, field) {
					++declared;
				}
			}
		}
		return declared == amount && bool(ui.frameStatus());
	}
};
} // namespace bench
