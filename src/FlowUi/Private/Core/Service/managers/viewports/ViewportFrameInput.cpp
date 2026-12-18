#include "FlowUi/Private/Core/Service/managers/viewports/ViewportFrameInput.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include <algorithm>
#include <iterator>
#include <limits>
#include <tuple>

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#endif

namespace FlowUi::detail::viewport_input {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void ViewportFrameInput::accumulateDevMemory(
	devSystems::DevContainerMemoryAccumulator& memory) const noexcept {
	memory.add(acceptedHits_.regions);
	memory.add(acceptedHits_.roots);
	memory.add(candidateHits_.regions);
	memory.add(candidateHits_.roots);
	memory.add(accepted_);
	memory.add(candidate_);
	memory.add(captures_);
	memory.add(pointers_);
	memory.add(traversal_);
	memory.add(events_);
	memory.add(stageEvents_);
	memory.add(presentedPointers_);
	memory.add(stagePointers_);
}
#endif

namespace {

[[nodiscard]] ViewportPointerIdentity identity(input::PointerSample pointer) noexcept {
	return {pointer.device, pointer.source, pointer.contact, pointer.kind};
}

[[nodiscard]] Point2D layoutPosition(input::PointerSample pointer, float scaleInverse) noexcept {
	return {pointer.horizontal * scaleInverse, pointer.vertical * scaleInverse};
}

[[nodiscard]] bool contains(ViewportRect bounds, Point2D point) noexcept {
	return bounds.width > 0 && bounds.height > 0 && point.x >= bounds.x && point.y >= bounds.y &&
		   point.x < static_cast<double>(bounds.x) + bounds.width &&
		   point.y < static_cast<double>(bounds.y) + bounds.height;
}

[[nodiscard]] bool clayContains(ViewportRect bounds, Point2D point) noexcept {
	return point.x >= bounds.x && point.y >= bounds.y && point.x <= bounds.x + bounds.width &&
		   point.y <= bounds.y + bounds.height;
}

[[nodiscard]] bool hits(const ClayHitRegion& region, Point2D point) noexcept {
	return clayContains(region.bounds, point) && (!region.clipped || clayContains(region.clip, point));
}

[[nodiscard]] ViewportPointerEventKind eventKind(input::PointerObservationKind kind) noexcept {
	using Source = input::PointerObservationKind;
	switch (kind) {
	case Source::Press: return ViewportPointerEventKind::Press;
	case Source::Release: return ViewportPointerEventKind::Release;
	case Source::Scroll: return ViewportPointerEventKind::Scroll;
	case Source::Cancel: return ViewportPointerEventKind::Cancel;
	case Source::Move: return ViewportPointerEventKind::Move;
	}
	return ViewportPointerEventKind::Cancel;
}

template <typename Observation>
[[nodiscard]] auto occurrenceOrder(const Observation& observation) noexcept {
	return std::tuple{observation.producer.packed(), observation.occurrence};
}

template <typename Observation>
[[nodiscard]] std::span<const Observation>
occurrenceRange(const std::vector<Observation>& observations, ViewportId producer,
				uint32_t occurrence) noexcept {
	const auto key = std::tuple{producer.packed(), occurrence};
	const auto first = std::lower_bound(observations.begin(), observations.end(), key,
		[](const Observation& observation, const auto& value) noexcept {
			return occurrenceOrder(observation) < value;
		});
	const auto last = std::upper_bound(first, observations.end(), key,
		[](const auto& value, const Observation& observation) noexcept {
			return value < occurrenceOrder(observation);
		});
	return {first, last};
}

} // namespace

std::optional<ViewportMappedPosition> ViewportFrameInput::map(
	const Occurrence& occurrence, Point2D point, bool windowInside) noexcept {
	const auto& bounds = occurrence.image.bounds;
	const auto mapped = mapViewportInput(
		ViewportMetrics{.pixelExtent = occurrence.camera.pixelExtent},
		{point.x - bounds.x, point.y - bounds.y}, {bounds.width, bounds.height},
		occurrence.image.fit, occurrence.image.uiToPixelScale);
	if (!mapped)
		return std::nullopt;
	const auto world = occurrence.camera.surfaceToWorld(mapped->pixels);
	if (!world)
		return std::nullopt;
	return ViewportMappedPosition{.surface = mapped->pixels,
								  .world = *world,
								  .configurationRevision = occurrence.camera.configurationRevision,
								  .contentRevision = occurrence.contentRevision,
								  .inside = windowInside && mapped->inside && contains(occurrence.image.clip, point)};
}

const ViewportFrameInput::Occurrence* ViewportFrameInput::accepted(
	ViewportId producer, uint32_t occurrence) const noexcept {
	const auto found = std::lower_bound(accepted_.begin(), accepted_.end(), occurrence,
		[](const Occurrence& entry, uint32_t id) noexcept { return entry.image.occurrence < id; });
	return found != accepted_.end() && found->image.occurrence == occurrence && found->producer == producer
			   ? &*found : nullptr;
}

const ViewportFrameInput::Occurrence* ViewportFrameInput::hit(Point2D point) const noexcept {
	for (auto root = acceptedHits_.roots.rbegin(); root != acceptedHits_.roots.rend(); ++root) {
		bool rootHit = false;
		for (size_t offset = root->count; offset > 0; --offset) {
			const auto& region = acceptedHits_.regions[root->first + offset - 1];
			if (!hits(region, point))
				continue;
			rootHit = true;
			const auto found = std::lower_bound(accepted_.begin(), accepted_.end(), region.occurrence,
				[](const Occurrence& entry, uint32_t occurrence) noexcept {
					return entry.image.occurrence < occurrence;
				});
			if (found == accepted_.end() || found->image.occurrence != region.occurrence)
				continue;
			const auto mapped = map(*found, point, true);
			if (mapped && mapped->inside)
				return &*found;
		}
		if (rootHit && root->captures)
			break;
	}
	return nullptr;
}

bool ViewportFrameInput::candidateHit(uint32_t occurrence, Point2D point) const noexcept {
	for (auto root = candidateHits_.roots.rbegin(); root != candidateHits_.roots.rend(); ++root) {
		bool rootHit = false;
		for (size_t offset = root->count; offset > 0; --offset) {
			const auto& region = candidateHits_.regions[root->first + offset - 1];
			if (!hits(region, point))
				continue;
			if (region.occurrence == occurrence)
				return true;
			rootHit = true;
		}
		if (rootHit && root->captures)
			return false;
	}
	return false;
}

bool ViewportFrameInput::captured(ViewportId producer, uint32_t occurrence,
								  const ViewportPointerIdentity& pointer) const noexcept {
	return std::any_of(captures_.begin(), captures_.end(), [&](const Capture& capture) noexcept {
		return capture.presented.producer == producer && capture.presented.image.occurrence == occurrence &&
			   identity(capture.last) == pointer;
	});
}

Status ViewportFrameInput::emit(const Occurrence& occurrence, input::PointerObservation observation,
								float uiScaleInverse, float scrollScale, bool shiftScroll) noexcept {
	if (nextSequence_ == std::numeric_limits<uint64_t>::max())
		return unexpectedError(makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::InputQueueEvent));
	if (events_.size() == events_.capacity())
		return unexpectedError(makeError(ErrorCode::PlatformInputQueueOverflow, ErrorSite::InputQueueEvent));
	const auto position = layoutPosition(observation.pointer, uiScaleInverse);
	const Point2D scroll = shiftScroll
						   ? Point2D{(observation.scrollX + observation.scrollY) * scrollScale, 0}
						   : Point2D{observation.scrollX * scrollScale, observation.scrollY * scrollScale};
	events_.emplace_back(ViewportPointerEvent{
		.presentedPosition = observation.pointer.valid ? map(occurrence, position, observation.pointer.inside)
													  : std::nullopt,
		.pointer = identity(observation.pointer),
		.position = position,
		.scroll = scroll,
		.sequence = nextSequence_++,
		.producer = occurrence.producer,
		.occurrence = occurrence.image.occurrence,
		.kind = eventKind(observation.kind),
		.button = observation.button,
		.hasPosition = observation.pointer.valid});
	return {};
}

Status ViewportFrameInput::cancel(const Capture& capture, float uiScaleInverse) noexcept {
	return emit(capture.presented, input::PointerObservation{
		.pointer = capture.last,
		.kind = input::PointerObservationKind::Cancel,
		.button = capture.button}, uiScaleInverse, 0, false);
}

Status ViewportFrameInput::route(input::PointerObservation observation, float uiScaleInverse,
								 float scrollScale, bool shiftScroll, bool focused,
								 bool suppressPrimary, uint32_t suppressedAnchor) {
	using Kind = input::PointerObservationKind;
	const auto pointer = identity(observation.pointer);
	if (observation.kind == Kind::Cancel) {
		for (auto capture = captures_.begin(); capture != captures_.end();) {
			const auto& last = capture->last;
			const bool match = observation.wholeSource
				? (pointer.device == 0 || (pointer.device == last.device &&
										   (pointer.source == 0 || pointer.source == last.source)))
				: identity(last) == pointer && capture->button == observation.button;
			if (!match) {
				++capture;
				continue;
			}
			if (observation.pointer.valid)
				capture->last = observation.pointer;
			const auto status = cancel(*capture, capture->scaleInverse);
			if (!status)
				return status;
			capture = captures_.erase(capture);
		}
		return {};
	}
	if (!focused || ((observation.kind == Kind::Press || observation.kind == Kind::Release) &&
					observation.button == PointerButton::Primary && suppressPrimary))
		return {};
	const bool buttonEvent = observation.kind == Kind::Press || observation.kind == Kind::Release;
	auto capture = std::find_if(captures_.rbegin(), captures_.rend(), [&](const Capture& entry) noexcept {
		return identity(entry.last) == pointer && (!buttonEvent || entry.button == observation.button);
	});
	if (observation.pointer.valid) {
		for (auto& entry : captures_)
			if (identity(entry.last) == pointer)
				entry.last = observation.pointer;
	}
	if (capture != captures_.rend() && observation.kind != Kind::Press) {
		if (!observation.pointer.valid)
			observation.pointer = capture->last;
		const auto status = emit(capture->presented, observation, capture->scaleInverse, scrollScale,
								 shiftScroll);
		if (observation.kind == Kind::Release)
			captures_.erase(std::prev(capture.base()));
		return status;
	}
	if (!observation.pointer.valid || !observation.pointer.inside)
		return {};
	const auto* target = hit(layoutPosition(observation.pointer, uiScaleInverse));
	if (!target || (target->image.occurrence == suppressedAnchor && observation.kind == Kind::Press &&
					observation.button == PointerButton::Primary))
		return {};
	if (observation.kind == Kind::Press && target->image.captureOnPress && capture == captures_.rend())
		captures_.emplace_back(Capture{*target, observation.pointer, uiScaleInverse, observation.button});
	return emit(*target, observation, uiScaleInverse, scrollScale, shiftScroll);
}

Status ViewportFrameInput::begin(const input::InputState& source, float uiScaleInverse,
								  float scrollSensitivity, bool shiftScroll, bool focused,
								  bool suppressPrimary, uint32_t suppressedAnchor) noexcept try {
	discard();
	frameScaleInverse_ = uiScaleInverse;
	events_.clear();
	presentedPointers_.clear();
	const auto observed = source.pointerEvents();
	if (observed.size() > (events_.max_size() - captures_.size()) / 2)
		return unexpectedError(makeError(ErrorCode::ArithmeticOverflow, ErrorSite::InputQueueEvent));
	if (!accepted_.empty() || !captures_.empty()) {
		events_.reserve(observed.size() * 2 + captures_.size());
		captures_.reserve(captures_.size() + observed.size());
	}
	const bool sourceChanged = source.syntheticFrame() != synthetic_;
	synthetic_ = source.syntheticFrame();
	const bool observedFocusCancel = std::any_of(observed.begin(), observed.end(), [](const auto& event) noexcept {
		return event.kind == input::PointerObservationKind::Cancel && event.wholeSource &&
			   event.pointer.device == 0;
	});
	// A native focus loss is already ordered in the batch. Preserve any press and movement
	// preceding it. A synthetic focus override may have no corresponding native event.
	const bool routeWhileUnfocused = !synthetic_ && observedFocusCancel;
	for (auto capture = captures_.begin(); capture != captures_.end();) {
		const auto* target = accepted(capture->presented.producer, capture->presented.image.occurrence);
		if (target && (focused || routeWhileUnfocused) && !sourceChanged &&
			!(suppressPrimary && capture->button == PointerButton::Primary)) {
			capture->presented = *target;
			capture->scaleInverse = acceptedScaleInverse_;
			++capture;
			continue;
		}
		const auto status = cancel(*capture, capture->scaleInverse);
		if (!status) {
			captures_.clear();
			return status;
		}
		capture = captures_.erase(capture);
	}
	for (const auto& event : observed) {
		const auto status = route(event, acceptedScaleInverse_, acceptedScaleInverse_ * scrollSensitivity,
								  shiftScroll, focused || routeWhileUnfocused, suppressPrimary, suppressedAnchor);
		if (!status) {
			captures_.clear();
			return status;
		}
	}
	std::sort(events_.begin(), events_.end(), [](const auto& left, const auto& right) noexcept {
		return std::tuple{occurrenceOrder(left), left.sequence} <
			   std::tuple{occurrenceOrder(right), right.sequence};
	});
	const auto samples = source.pointers();
	pointers_.assign(samples.begin(), samples.end());
	if (suppressPrimary || !focused)
		for (auto& sample : pointers_)
			sample.buttons = focused ? static_cast<uint8_t>(sample.buttons & ~1u) : 0;
	if (pointers_.size() != 0 && accepted_.size() > presentedPointers_.max_size() / pointers_.size())
		return unexpectedError(makeError(ErrorCode::ArithmeticOverflow, ErrorSite::InputBeginFrame));
	presentedPointers_.reserve(accepted_.size() * pointers_.size());
	for (const auto& sample : pointers_) {
		const auto point = layoutPosition(sample, acceptedScaleInverse_);
		const auto* target = sample.valid && sample.inside ? hit(point) : nullptr;
		for (const auto& entry : accepted_) {
			const auto at = sample.valid ? map(entry, point, sample.inside) : std::nullopt;
			const bool holds = captured(entry.producer, entry.image.occurrence, identity(sample));
			presentedPointers_.emplace_back(ViewportPointerState{
				.presentedPosition = at,
				.pointer = identity(sample),
				.producer = entry.producer,
				.occurrence = entry.image.occurrence,
				.buttons = sample.buttons,
				.captured = holds,
				.routedToOccurrence = holds || target == &entry});
		}
	}
	std::sort(presentedPointers_.begin(), presentedPointers_.end(), [](const auto& left, const auto& right) noexcept {
		return occurrenceOrder(left) < occurrenceOrder(right);
	});
	return {};
} catch (...) {
	captures_.clear();
	events_.clear();
	presentedPointers_.clear();
	return unexpectedError(currentExceptionError(ErrorSite::InputBeginFrame));
}

Result<renderer::ViewportContextInput> ViewportFrameInput::stage(
	ViewportId producer, const ViewportCameraSnapshot& camera, uint64_t contentRevision,
	std::span<const ViewportImageOccurrence> occurrences) noexcept try {
	if (occurrences.empty())
		return renderer::ViewportContextInput{};
	if (!capturedClay_) {
		const auto status = captureClayHits(candidateHits_, traversal_);
		if (!status)
			return unexpectedError(status.error());
		capturedClay_ = true;
	}
	stagePointers_.clear();
	stageEvents_.clear();
	if ((pointers_.size() != 0 && occurrences.size() > stagePointers_.max_size() / pointers_.size()) ||
		occurrences.size() > candidate_.max_size() - candidate_.size())
		return unexpectedError(makeError(ErrorCode::ArithmeticOverflow, ErrorSite::ViewportPrepare));
	candidate_.reserve(candidate_.size() + occurrences.size());
	stagePointers_.reserve(occurrences.size() * pointers_.size());
	for (const auto& occurrence : occurrences) {
		const Occurrence entry{camera, occurrence, contentRevision, producer};
		candidate_.emplace_back(entry);
		const auto* previous = accepted(producer, occurrence.occurrence);
		for (const auto& sample : pointers_) {
			const auto point = layoutPosition(sample, frameScaleInverse_);
			const auto at = sample.valid ? map(entry, point, sample.inside) : std::nullopt;
			const bool holds = captured(producer, occurrence.occurrence, identity(sample));
			stagePointers_.emplace_back(ViewportPointerState{
				.presentedPosition = previous && sample.valid
									 ? map(*previous, layoutPosition(sample, acceptedScaleInverse_), sample.inside)
									 : std::nullopt,
				.candidatePosition = at,
				.pointer = identity(sample),
				.producer = producer,
				.occurrence = occurrence.occurrence,
				.buttons = sample.buttons,
				.captured = holds,
				.routedToOccurrence = holds || (at && at->inside && candidateHit(occurrence.occurrence, point))});
		}
	}
	// An event belongs to the accepted occurrence even when the new layout omits it.
	const auto first = std::lower_bound(events_.begin(), events_.end(), producer.packed(),
		[](const auto& event, uint64_t key) noexcept { return event.producer.packed() < key; });
	const auto last = std::upper_bound(first, events_.end(), producer.packed(),
		[](uint64_t key, const auto& event) noexcept { return key < event.producer.packed(); });
	stageEvents_.assign(first, last);
	std::sort(stageEvents_.begin(), stageEvents_.end(),
		[](const auto& left, const auto& right) noexcept { return left.sequence < right.sequence; });
	return renderer::ViewportContextInput{occurrences, stagePointers_, stageEvents_};
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
}

ViewportInputSnapshot ViewportFrameInput::input(ViewportId producer, uint32_t occurrence) const noexcept {
	return {occurrenceRange(presentedPointers_, producer, occurrence),
			occurrenceRange(events_, producer, occurrence)};
}

void ViewportFrameInput::commit() noexcept {
	std::sort(candidate_.begin(), candidate_.end(), [](const Occurrence& left, const Occurrence& right) noexcept {
		return left.image.occurrence < right.image.occurrence;
	});
	accepted_.swap(candidate_);
	std::swap(acceptedHits_, candidateHits_);
	acceptedScaleInverse_ = frameScaleInverse_;
	discard();
}

void ViewportFrameInput::discard() noexcept {
	capturedClay_ = false;
	candidate_.clear();
	candidateHits_.regions.clear();
	candidateHits_.roots.clear();
	stagePointers_.clear();
	stageEvents_.clear();
}

} // namespace FlowUi::detail::viewport_input
