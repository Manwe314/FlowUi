#include "FlowUi/Private/Core/UserInterface/PointerInteraction.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include <algorithm>
#include <bit>
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#endif

namespace FlowUi::detail::manager_storage {
namespace {
using Kind = input::PointerObservationKind;

[[nodiscard]] bool sameSource(const input::PointerSample& first,
							  const input::PointerSample& second) noexcept {
	return first.device == second.device && first.source == second.source &&
		   first.contact == second.contact && first.kind == second.kind;
}

[[nodiscard]] bool cancels(const input::PointerObservation& event,
						   const input::PointerSample& source) noexcept {
	if (!event.wholeSource)
		return sameSource(source, event.pointer) && event.button == PointerButton::Primary;
	return event.pointer.device == 0 ||
		   (event.pointer.device == source.device &&
			(event.pointer.source == 0 || event.pointer.source == source.source));
}
} // namespace

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void PointerInteraction::accumulateDevMemory(
	devSystems::DevContainerMemoryAccumulator& memory) const noexcept {
	memory.add(targets_);
	memory.add(indices_);
	memory.add(captured_);
	memory.add(primaryHits_);
	memory.add(traversal_);
	memory.add(hits_);
}
#endif

void PointerInteraction::reset() noexcept {
	captured_.clear();
	targets_.clear();
	events_ = {};
	wasDown_ = false;
	active_ = false;
}

void PointerInteraction::begin(const input::InputState* source, float inverseScale,
							   bool suppressPrimary) {
	const bool synthetic = source && source->syntheticFrame();
	if (synthetic != synthetic_ || suppressPrimary)
		reset();
	synthetic_ = synthetic;
	ordered_ = source != nullptr;
	suppressed_ = suppressPrimary;
	inverseScale_ = inverseScale;
	events_ = source ? source->pointerEvents() : std::span<const input::PointerObservation>{};
	targets_.clear();
	blocked_ = false;
}

Clay_Vector2 PointerInteraction::position(const input::PointerSample& sample) const noexcept {
	return {sample.horizontal * inverseScale_, sample.vertical * inverseScale_};
}

std::optional<Clay_Vector2> PointerInteraction::firstPress(const FrameInput& frame) const noexcept {
	if (suppressed_ || (!synthetic_ && !frame.windowFocused))
		return std::nullopt;
	if (ordered_) {
		for (const auto& event : events_)
			if (event.kind == Kind::Press && event.primary &&
				event.button == PointerButton::Primary && event.pointer.valid &&
				event.pointer.inside)
				return position(event.pointer);
	} else if (frame.pointerInside && frame.mouseDown[0] && !wasDown_) {
		return Clay_Vector2{frame.mouseX, frame.mouseY};
	}
	return std::nullopt;
}

void PointerInteraction::declare(uint32_t clayId, uint64_t identity, PointerPolicy policy,
								 Declaration kind, bool skipEvents) {
	if (!clayId)
		return;
	targets_.emplace_back(Target{identity, clayId, policy, kind, skipEvents, false});
}

size_t PointerInteraction::slot(uint32_t clayId) const noexcept {
	const auto mask = indices_.size() - 1;
	auto index = static_cast<size_t>(clayId) & mask;
	while (indices_[index] && targets_[indices_[index] - 1].clayId != clayId)
		index = (index + 1) & mask;
	return index;
}

const PointerInteraction::Target* PointerInteraction::find(uint32_t clayId) const noexcept {
	if (targets_.empty())
		return nullptr;
	const auto index = indices_[slot(clayId)];
	return index ? &targets_[index - 1] : nullptr;
}

void PointerInteraction::prepareTargets(WindowId window) {
	ambiguous_ = false;
	if (targets_.empty())
		return;
	// IDs are already hashes. A half-full index keeps the policy declarations
	// contiguous, in build order, without sorting them on every layout.
	indices_.assign(std::bit_ceil(targets_.size() * 2), 0);
	const auto isElement = [](Declaration kind) {
		return kind == Declaration::Element || kind == Declaration::Inferred;
	};
	uint32_t ordinal = 0;
	for (const auto& entry : targets_) {
		++ordinal;
		auto& index = indices_[slot(entry.clayId)];
		if (!index) {
			index = ordinal;
			continue;
		}
		auto& current = targets_[index - 1];
		if (current.ambiguous)
			continue;
		if ((isElement(entry.kind) && isElement(current.kind)) ||
			(current.identity && entry.identity && current.identity != entry.identity)) {
			ambiguous_ = true;
			current.ambiguous = true;
			current.policy = {PointerResponse::Block, PointerResponse::Block};
			reportErrorEvent(
				{.error = makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerEndFrame,
									window, entry.clayId),
				 .kind = ErrorEventKind::Resolved,
				 .resolution = ErrorResolution::Rejected});
		} else if (entry.kind == Declaration::Field) {
			// A custom field often uses its own otherwise passive root for editing.
			if (current.kind == Declaration::Inferred &&
				current.policy.primary == PointerResponse::Ignore)
				current.policy.primary = PointerResponse::Consume;
		} else {
			if (entry.identity)
				current.identity = entry.identity;
			current.policy = entry.policy;
			if (entry.kind == Declaration::Override && current.kind == Declaration::Inferred)
				current.kind = Declaration::Element;
			if (isElement(entry.kind)) {
				current.kind = entry.kind;
				current.skipEvents = entry.skipEvents;
			}
		}
	}
}

void PointerInteraction::pick(Clay_Vector2 point, InteractionSnapshot* hover, bool primary,
							  uint32_t suppressedAnchor) {
	bool rootCaptured = false;
	requireApiSuccess(collectPointerHits(point, traversal_, hits_, rootCaptured));
	if (primary) {
		primaryHits_.clear();
		blocked_ = rootCaptured;
	}
	bool hoverConsumed = !hover;
	bool primaryConsumed = !primary;
	for (const auto id : hits_) {
		if (ambiguous_ && hasAmbiguousChild(id)) {
			if (!primaryConsumed)
				blocked_ = true;
			break;
		}
		const auto* target = find(id);
		// Preserve passive raw Clay ID queries, including named parts used by runLogic.
		const PointerPolicy policy =
			target ? target->policy
				   : PointerPolicy{PointerResponse::PassThrough, PointerResponse::PassThrough};
		if (!hoverConsumed) {
			if (policy.hover == PointerResponse::PassThrough ||
				policy.hover == PointerResponse::Consume)
				hover->hoveredElementIds.emplace_back(id);
			hoverConsumed =
				policy.hover == PointerResponse::Block || policy.hover == PointerResponse::Consume;
		}
		if (!primaryConsumed) {
			const auto response = id == suppressedAnchor ? PointerResponse::Block : policy.primary;
			if (response == PointerResponse::PassThrough || response == PointerResponse::Consume)
				primaryHits_.emplace_back(Recipient{target ? target->identity : 0, id, response});
			primaryConsumed =
				response == PointerResponse::Block || response == PointerResponse::Consume;
			if (primaryConsumed)
				blocked_ = response == PointerResponse::Block;
		}
		if (hoverConsumed && primaryConsumed)
			break;
	}
}

void PointerInteraction::resolve(WindowId window, const FrameInput& frame, bool popupSuppressed,
								 uint32_t suppressedAnchor, InteractionSnapshot& current) {
	prepareTargets(window);
	const bool outside = !frame.pointerInside;
	bool needsHover = !outside;
	const Clay_Vector2 finalPoint{frame.mouseX, frame.mouseY};
	std::optional<Clay_Vector2> previousPoint;
	auto primaryAt = [&](Clay_Vector2 point) {
		if (previousPoint && previousPoint->x == point.x && previousPoint->y == point.y)
			return;
		previousPoint = point;
		const bool useHover = needsHover && point.x == finalPoint.x && point.y == finalPoint.y;
		pick(point, useHover ? &current : nullptr, true, suppressedAnchor);
		if (useHover)
			needsHover = false;
	};

	// Validate the original recipient identities against this build. Losing a
	// consumer ends the entire gesture, while an observer can drop out alone.
	bool lostOwner = false;
	std::erase_if(captured_, [&](const Recipient& previous) {
		const auto* target = find(previous.clayId);
		const bool missing =
			!hasPointerElement(previous.clayId) ||
			(target ? target->skipEvents || target->identity != previous.identity ||
						  target->policy.primary != previous.response
					: previous.identity != 0 || previous.response == PointerResponse::Consume);
		if (missing && previous.response == PointerResponse::Consume)
			lostOwner = true;
		return missing;
	});
	if (lostOwner || popupSuppressed || suppressed_ || (!synthetic_ && !frame.windowFocused))
		captured_.clear();

	const auto owner = [&]() -> uint32_t {
		return !captured_.empty() && captured_.back().response == PointerResponse::Consume
				   ? captured_.back().clayId
				   : 0;
	};
	// Defer appending a same-poll press until we know whether it was cancelled.
	std::optional<Clay_Vector2> pendingPress;
	auto press = [&](Clay_Vector2 point, const input::PointerSample& sample) {
		if (active_)
			return;
		active_ = true;
		primaryAt(point);
		pendingPress = point;
		captured_ = primaryHits_;
		source_ = sample;
	};
	const auto cancel = [&] {
		active_ = false;
		captured_.clear();
		pendingPress.reset();
	};
	auto release = [&](Clay_Vector2 point, bool inside) {
		active_ = false;
		if (pendingPress || !captured_.empty())
			current.primaryPositions.emplace_back(
				InteractionSnapshot::PrimaryPositions{pendingPress, point, owner()});
		const bool blockedAtPress = blocked_;
		if (inside && !captured_.empty())
			primaryAt(point);
		if (blocked_ != blockedAtPress)
			previousPoint.reset();
		blocked_ = blockedAtPress;
		const bool samePoint =
			pendingPress && pendingPress->x == point.x && pendingPress->y == point.y;
		const bool multiple = current.primaryPositions.size() > 1;
		for (const auto& recipient : captured_) {
			const bool eligible =
				inside && (samePoint || std::ranges::any_of(primaryHits_, [&](const auto& hit) {
							   return hit.clayId == recipient.clayId &&
									  hit.response == recipient.response &&
									  hit.identity == recipient.identity;
						   }));
			if (eligible) {
				const Clay_ElementId id{.id = recipient.clayId};
				if (pendingPress && (!multiple || !current.isPressed(id)))
					current.pressedElementIds.emplace_back(recipient.clayId);
				if (!multiple || !current.isReleased(id))
					current.releasedElementIds.emplace_back(recipient.clayId);
			}
		}
		pendingPress.reset();
		captured_.clear();
	};

	if (!suppressed_ && !popupSuppressed && (synthetic_ || frame.windowFocused)) {
		if (ordered_) {
			for (const auto& event : events_) {
				if (active_ && event.kind == Kind::Cancel && cancels(event, source_)) {
					cancel();
				} else if (event.primary && event.button == PointerButton::Primary &&
						   event.kind == Kind::Press && event.pointer.valid &&
						   event.pointer.inside) {
					press(position(event.pointer), event.pointer);
				} else if (active_ && event.button == PointerButton::Primary &&
						   event.kind == Kind::Release && sameSource(source_, event.pointer)) {
					if (event.pointer.valid)
						release(position(event.pointer), event.pointer.inside);
					else
						cancel();
				}
			}
		} else if (frame.mouseDown[0] && !wasDown_ && !outside) {
			press(finalPoint, {});
		} else if (!frame.mouseDown[0] && wasDown_) {
			release(finalPoint, !outside);
		}
	}
	if (!frame.mouseDown[0])
		cancel();
	if (pendingPress) {
		current.primaryPositions.emplace_back(
			InteractionSnapshot::PrimaryPositions{pendingPress, {}, owner()});
		for (const auto& recipient : captured_)
			if (current.primaryPositions.size() == 1 ||
				!current.isPressed(Clay_ElementId{.id = recipient.clayId}))
				current.pressedElementIds.emplace_back(recipient.clayId);
	} else if (wasDown_ && frame.mouseDown[0]) {
		for (const auto& recipient : captured_)
			current.heldElementIds.emplace_back(recipient.clayId);
	}
	if (needsHover)
		pick(finalPoint, &current, false, 0);
	wasDown_ = frame.mouseDown[0];
	events_ = {};
}

} // namespace FlowUi::detail::manager_storage
