#pragma once

#include <cstdint>
#include <optional>
#include <vector>

#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#include "clay.h"

namespace FlowUi {

/**
 * @brief Choose whether a hit receives a pointer event and whether targets behind it can receive it.
 */
enum class PointerResponse : std::uint8_t {
	Consume,	 /**< Receive and stop. */
	PassThrough, /**< Receive and continue. */
	Ignore,		 /**< Continue without receiving. */
	Block		 /**< Stop without receiving. */
};

/**
 * @brief Route hover and primary gestures independently in front-to-back hit order.
 *
 * A default-constructed policy consumes both channels. A raw Clay hit without
 * a policy passes both channels through. ElementBuilder infers a policy from
 * the definition's hooks unless overridden. A primary press selects gesture
 * recipients while hover follows the pointer independently.
 */
struct PointerPolicy {
	/** Response to hovering over this surface. */
	PointerResponse hover = PointerResponse::Consume;
	/** Response to a primary press and its subsequent hold and release. */
	PointerResponse primary = PointerResponse::Consume;
};

namespace detail::manager_storage {
enum class PointerDeclaration : uint8_t { Element, Inferred, Override, Field };
}

/**
 * @brief Snapshot of per-element interaction state for one completed frame.
 *
 * InteractionSnapshot records the Clay elements that were hovered, pressed,
 * held, or released when FlowUi finalized a frame. Element callbacks receive
 * the previous completed snapshot so they can query stable interaction results
 * while constructing the next frame. References obtained from UiManager borrow its
 * snapshot and should not be retained as immutable history across later frames.
 * The boolean queries accept Clay_ElementId, FlowElementID, GlobalFlowID
 * and FlowElementPartID. positionsFor() takes a numeric Clay ID.
 *
 * Primary press recipients retain the gesture through movement. A release
 * activates only recipients still eligible at its position. A complete click
 * within a frame can place the same ID in both press and release lists.
 * Losing the consuming owner cancels the gesture. A pass-through observer
 * can drop out independently.
 *
 * @par Example
 * @code{.cpp}
 * const bool hovered = snapshot.isHovered(clayId);
 * const bool pressed = snapshot.isPressed(localId);
 * const bool held = snapshot.isHeld(globalId);
 * const bool released = snapshot.isReleased(partId);
 * @endcode
 */
struct InteractionSnapshot {
	/**
	 * @brief Elements hovered during the snapshot.
	 *
	 * Filtered in front-to-back order against the completed layout.
	 */
	std::vector<uint32_t> hoveredElementIds;

	/**
	 * @brief Eligible recipients of a primary press in this snapshot.
	 *
	 * A press and release in the same frame can put the same ID in both lists.
	 */
	std::vector<uint32_t> pressedElementIds;

	/**
	 * @brief Elements held during the snapshot.
	 *
	 * Filled while the element retains a primary press, even outside its bounds,
	 * after the initial press frame.
	 */
	std::vector<uint32_t> heldElementIds;

	/**
	 * @brief Press recipients still eligible at the primary release position.
	 *
	 * A drag can end outside the control without adding its ID to this list.
	 * Use positionsFor() to check for a release coordinate in that case.
	 */
	std::vector<uint32_t> releasedElementIds;

	/**
	 * @brief Primary button transitions in window layout coordinates for one gesture.
	 *
	 * Only edges observed in this frame have coordinates. A click completed within
	 * one frame can populate both fields. Cancellation supplies no release point.
	 */
	struct PrimaryPositions {
		/** Press origin when the gesture began in this frame. */
		std::optional<Clay_Vector2> press;
		/** Release location, even when the owner is no longer under the pointer. */
		std::optional<Clay_Vector2> release;
		/** Clay ID of the consuming press recipient, or zero if no surface consumed it. */
		uint32_t owner = 0;
	};
	/** Recorded primary transitions in event order, including releases outside their owner. */
	std::vector<PrimaryPositions> primaryPositions;

	/**
	 * @brief Return the last entry for a consuming Clay ID, or zero and empty positions if absent.
	 *
	 * Pass zero for a gesture without a consuming owner. For a strong ID, pass its
	 * FlowIDToClayID() value. Check the optional coordinates before reading them.
	 */
	[[nodiscard]] PrimaryPositions positionsFor(uint32_t clayId) const noexcept {
		for (auto entry = primaryPositions.rbegin(); entry != primaryPositions.rend(); ++entry)
			if (entry->owner == clayId)
				return *entry;
		return {};
	}

	// Compare the stored Clay identifier values rather than object addresses.
private:
	static bool contains(const std::vector<uint32_t>& list, uint32_t id)
	{
		for (const uint32_t item : list) {
			if (item == id) {
				return true;
			}
		}
		return false;
	}

public:

	/**
	 * @brief Return whether the element was hovered in this snapshot.
	 * @param id Element id to query.
	 * @retval true The element appears in hoveredElementIds.
	 * @retval false The element does not appear in hoveredElementIds.
	 */
	[[nodiscard]] bool isHovered(Clay_ElementId id) const noexcept { return contains(hoveredElementIds, id.id); }
	/** @brief Return whether the folded Flow identity appears in the hovered list of this snapshot. */
	[[nodiscard]] bool isHovered(FlowElementID id) const noexcept {
		return contains(hoveredElementIds, FlowIDToClayID(id));
	}
	/** @brief Return whether the folded Flow identity appears in the hovered list of this snapshot. */
	[[nodiscard]] bool isHovered(GlobalFlowID id) const noexcept {
		return contains(hoveredElementIds, FlowIDToClayID(id));
	}
	/** @brief Return whether the folded Flow identity appears in the hovered list of this snapshot. */
	[[nodiscard]] bool isHovered(FlowElementPartID id) const noexcept {
		return contains(hoveredElementIds, FlowIDToClayID(id));
	}

	/**
	 * @brief Return whether the element was pressed in this snapshot.
	 * @param id Element id to query.
	 * @retval true The element appears in pressedElementIds.
	 * @retval false The element does not appear in pressedElementIds.
	 */
	[[nodiscard]] bool isPressed(Clay_ElementId id) const noexcept { return contains(pressedElementIds, id.id); }
	/** @brief Return whether the folded Flow identity appears in the pressed list of this snapshot. */
	[[nodiscard]] bool isPressed(FlowElementID id) const noexcept {
		return contains(pressedElementIds, FlowIDToClayID(id));
	}
	/** @brief Return whether the folded Flow identity appears in the pressed list of this snapshot. */
	[[nodiscard]] bool isPressed(GlobalFlowID id) const noexcept {
		return contains(pressedElementIds, FlowIDToClayID(id));
	}
	/** @brief Return whether the folded Flow identity appears in the pressed list of this snapshot. */
	[[nodiscard]] bool isPressed(FlowElementPartID id) const noexcept {
		return contains(pressedElementIds, FlowIDToClayID(id));
	}

	/**
	 * @brief Return whether the element was held in this snapshot.
	 * @param id Element id to query.
	 * @retval true The element appears in heldElementIds.
	 * @retval false The element does not appear in heldElementIds.
	 */
	[[nodiscard]] bool isHeld(Clay_ElementId id) const noexcept { return contains(heldElementIds, id.id); }
	/** @brief Return whether the folded Flow identity appears in the held list of this snapshot. */
	[[nodiscard]] bool isHeld(FlowElementID id) const noexcept {
		return contains(heldElementIds, FlowIDToClayID(id));
	}
	/** @brief Return whether the folded Flow identity appears in the held list of this snapshot. */
	[[nodiscard]] bool isHeld(GlobalFlowID id) const noexcept {
		return contains(heldElementIds, FlowIDToClayID(id));
	}
	/** @brief Return whether the folded Flow identity appears in the held list of this snapshot. */
	[[nodiscard]] bool isHeld(FlowElementPartID id) const noexcept {
		return contains(heldElementIds, FlowIDToClayID(id));
	}

	/**
	 * @brief Return whether the element was released in this snapshot.
	 * @param id Element id to query.
	 * @retval true The element appears in releasedElementIds.
	 * @retval false The element does not appear in releasedElementIds.
	 */
	[[nodiscard]] bool isReleased(Clay_ElementId id) const noexcept { return contains(releasedElementIds, id.id); }
	/** @brief Return whether the folded Flow identity appears in the released list of this snapshot. */
	[[nodiscard]] bool isReleased(FlowElementID id) const noexcept {
		return contains(releasedElementIds, FlowIDToClayID(id));
	}
	/** @brief Return whether the folded Flow identity appears in the released list of this snapshot. */
	[[nodiscard]] bool isReleased(GlobalFlowID id) const noexcept {
		return contains(releasedElementIds, FlowIDToClayID(id));
	}
	/** @brief Return whether the folded Flow identity appears in the released list of this snapshot. */
	[[nodiscard]] bool isReleased(FlowElementPartID id) const noexcept {
		return contains(releasedElementIds, FlowIDToClayID(id));
	}
};


} // namespace FlowUi
