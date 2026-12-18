#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include "FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#endif

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

#include "FlowUi/Private/Core/UserInterface/popups/PopupManagerState.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ManagerStateAccess.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/storage/StorageSystemSelection.hpp"
#include "FlowUi/Public/Core/Runtime/input/InputTypes.hpp"

namespace {

using FlowUi::PopupAnchorKind;
using FlowUi::PopupAttachmentPoint;
using FlowUi::PopupLayer;
using FlowUi::PopupOutsidePressPolicy;
using FlowUi::PopupOverflowPolicy;
using FlowUi::PopupPlacement;
using FlowUi::detail::manager_storage::PopupManagerState;
using FlowUi::detail::manager_storage::PopupRecord;
using FlowUi::detail::manager_storage::PopupRecordFlag;
using FlowUi::detail::manager_storage::PopupManagerFlag;

constexpr size_t kEscapeKey = 256u;
constexpr uint32_t kPopupLayerCapacity = 1000u;
constexpr std::array<int16_t, 3> kPopupLayerBase{10000, 11000, 12000};

struct ResolvedAnchor {
	Clay_ElementId parentId{};
	Clay_FloatingAttachToElement attachTo = CLAY_ATTACH_TO_NONE;
	Clay_BoundingBox bounds{};
	bool valid = false;
	bool hasGeometry = false;
	bool pointAnchor = false;
};

[[nodiscard]] Clay_ElementId clayElementId(uint64_t value) noexcept {
	const uint32_t id = FlowUi::FlowIDToClayID(FlowUi::FlowElementID{.value = value});
	return Clay_ElementId{
		.id = id,
		.offset = 0,
		.baseId = id,
		.stringId = {},
	};
}

[[nodiscard]] size_t layerIndex(PopupLayer layer) noexcept {
	switch (layer) {
	case PopupLayer::CasualPopup: return 0;
	case PopupLayer::WarningPopup: return 1;
	case PopupLayer::CriticalPopup: return 2;
	}
	return 0;
}

[[nodiscard]] int pointX(PopupAttachmentPoint point) noexcept {
	return static_cast<int>(point) % 3;
}

[[nodiscard]] int pointY(PopupAttachmentPoint point) noexcept {
	return static_cast<int>(point) / 3;
}

[[nodiscard]] PopupAttachmentPoint makePoint(int x, int y) noexcept {
	return static_cast<PopupAttachmentPoint>(y * 3 + x);
}

[[nodiscard]] PopupAttachmentPoint mirrorPointX(PopupAttachmentPoint point) noexcept {
	return makePoint(2 - pointX(point), pointY(point));
}

[[nodiscard]] PopupAttachmentPoint mirrorPointY(PopupAttachmentPoint point) noexcept {
	return makePoint(pointX(point), 2 - pointY(point));
}

[[nodiscard]] PopupPlacement mirrorPlacementX(PopupPlacement placement) noexcept {
	placement.anchorPoint = mirrorPointX(placement.anchorPoint);
	placement.popupPoint = mirrorPointX(placement.popupPoint);
	placement.offset.x = -placement.offset.x;
	return placement;
}

[[nodiscard]] PopupPlacement mirrorPlacementY(PopupPlacement placement) noexcept {
	placement.anchorPoint = mirrorPointY(placement.anchorPoint);
	placement.popupPoint = mirrorPointY(placement.popupPoint);
	placement.offset.y = -placement.offset.y;
	return placement;
}

[[nodiscard]] bool samePlacement(const PopupPlacement& lhs, const PopupPlacement& rhs) noexcept {
	return lhs.anchorPoint == rhs.anchorPoint && lhs.popupPoint == rhs.popupPoint &&
		lhs.offset.x == rhs.offset.x && lhs.offset.y == rhs.offset.y;
}

[[nodiscard]] float axisPoint(float start, float extent, int point) noexcept {
	if (point == 1) return start + extent * 0.5f;
	if (point == 2) return start + extent;
	return start;
}

[[nodiscard]] Clay_BoundingBox popupBounds(
	const Clay_BoundingBox& anchor,
	Clay_Dimensions popupSize,
	const PopupPlacement& placement) noexcept {
	const float anchorX = axisPoint(anchor.x, anchor.width, pointX(placement.anchorPoint));
	const float anchorY = axisPoint(anchor.y, anchor.height, pointY(placement.anchorPoint));
	const float popupOriginX = axisPoint(0.0f, popupSize.width, pointX(placement.popupPoint));
	const float popupOriginY = axisPoint(0.0f, popupSize.height, pointY(placement.popupPoint));
	return Clay_BoundingBox{
		.x = anchorX - popupOriginX + placement.offset.x,
		.y = anchorY - popupOriginY + placement.offset.y,
		.width = popupSize.width,
		.height = popupSize.height,
	};
}

[[nodiscard]] bool fits(const Clay_BoundingBox& bounds, const Clay_BoundingBox& viewport) noexcept {
	return bounds.x >= viewport.x && bounds.y >= viewport.y &&
		bounds.x + bounds.width <= viewport.x + viewport.width &&
		bounds.y + bounds.height <= viewport.y + viewport.height;
}

[[nodiscard]] float overflowScore(
	const Clay_BoundingBox& bounds,
	const Clay_BoundingBox& viewport) noexcept {
	const float left = std::max(viewport.x - bounds.x, 0.0f);
	const float right = std::max(
		bounds.x + bounds.width - (viewport.x + viewport.width), 0.0f);
	const float top = std::max(viewport.y - bounds.y, 0.0f);
	const float bottom = std::max(
		bounds.y + bounds.height - (viewport.y + viewport.height), 0.0f);
	return left + right + top + bottom;
}

[[nodiscard]] PopupPlacement resolveOverflow(
	PopupPlacement requested,
	const PopupOverflowPolicy& policy,
	const Clay_BoundingBox& anchor,
	Clay_Dimensions popupSize,
	const Clay_BoundingBox& viewport) noexcept {
	const Clay_BoundingBox requestedBounds = popupBounds(anchor, popupSize, requested);
	if (fits(requestedBounds, viewport)) return requested;

	std::array<PopupPlacement, 4> candidates{};
	size_t candidateCount = 0;
	auto appendCandidate = [&](PopupPlacement candidate) {
		for (size_t i = 0; i < candidateCount; ++i) {
			if (samePlacement(candidates[i], candidate)) return;
		}
		candidates[candidateCount++] = candidate;
	};

	appendCandidate(requested);
	if (policy.flipY) appendCandidate(mirrorPlacementY(requested));
	if (policy.flipX) appendCandidate(mirrorPlacementX(requested));
	if (policy.flipX && policy.flipY) {
		appendCandidate(mirrorPlacementX(mirrorPlacementY(requested)));
	}

	size_t selectedIndex = 0;
	float selectedScore = overflowScore(requestedBounds, viewport);
	for (size_t i = 1; i < candidateCount; ++i) {
		const Clay_BoundingBox bounds = popupBounds(anchor, popupSize, candidates[i]);
		if (fits(bounds, viewport)) return candidates[i];
		const float score = overflowScore(bounds, viewport);
		if (score < selectedScore) {
			selectedIndex = i;
			selectedScore = score;
		}
	}

	PopupPlacement resolved = candidates[selectedIndex];
	if (!policy.shiftToFit) return resolved;

	const Clay_BoundingBox selectedBounds = popupBounds(anchor, popupSize, resolved);
	const float maximumX = viewport.x + std::max(0.0f, viewport.width - popupSize.width);
	const float maximumY = viewport.y + std::max(0.0f, viewport.height - popupSize.height);
	const float correctedX = std::clamp(selectedBounds.x, viewport.x, maximumX);
	const float correctedY = std::clamp(selectedBounds.y, viewport.y, maximumY);
	resolved.offset.x += correctedX - selectedBounds.x;
	resolved.offset.y += correctedY - selectedBounds.y;
	return resolved;
}

[[nodiscard]] bool validExpectedSize(const std::optional<Clay_Dimensions>& size) noexcept {
	return size.has_value() && std::isfinite(size->width) && std::isfinite(size->height) &&
		size->width >= 0.0f && size->height >= 0.0f;
}

[[nodiscard]] bool containsPoint(
	const Clay_BoundingBox& bounds,
	float x,
	float y) noexcept {
	return x >= bounds.x && x <= bounds.x + bounds.width &&
		y >= bounds.y && y <= bounds.y + bounds.height;
}

bool markDismissed(PopupRecord& record) noexcept {
	if (record.flags.has_flag(PopupRecordFlag::dismissed)) return false;
	record.flags.set_flag(PopupRecordFlag::dismissed, true);
	record.flags.set_flag(PopupRecordFlag::dismissal_pending, true);
	return true;
}

ResolvedAnchor resolveAnchor(
	const FlowUi::PopupAnchor& anchor,
	PopupRecord& record,
	const PopupManagerState& state) {
	ResolvedAnchor result{};
	switch (anchor.kind) {
	case PopupAnchorKind::Parent: {
		result.attachTo = CLAY_ATTACH_TO_PARENT;
		result.valid = true;
		const uint32_t openParentId = Clay_GetOpenElementId();
		if (openParentId != 0) {
			result.parentId = Clay_ElementId{
				.id = openParentId,
				.offset = 0,
				.baseId = openParentId,
				.stringId = {},
			};
			const Clay_ElementData parentData = Clay_GetElementData(result.parentId);
			if (parentData.found) {
				result.bounds = parentData.boundingBox;
				result.hasGeometry = true;
			}
		}
		break;
	}
	case PopupAnchorKind::Element: {
		if (anchor.elementValue == 0) break;
		result.attachTo = CLAY_ATTACH_TO_ELEMENT_WITH_ID;
		result.parentId = clayElementId(anchor.elementValue);
		const Clay_ElementData parentData = Clay_GetElementData(result.parentId);
		if (!parentData.found) break;
		result.bounds = parentData.boundingBox;
		result.valid = true;
		result.hasGeometry = true;
		break;
	}
	case PopupAnchorKind::PointerSnapshot:
		if (!record.flags.has_flag(PopupRecordFlag::has_pointer_snapshot)) {
			record.pointerSnapshot = state.pointerPosition;
			record.flags.set_flag(PopupRecordFlag::has_pointer_snapshot, true);
		}
		result.attachTo = CLAY_ATTACH_TO_ROOT;
		result.bounds = Clay_BoundingBox{
			.x = record.pointerSnapshot.x,
			.y = record.pointerSnapshot.y,
		};
		result.valid = true;
		result.hasGeometry = true;
		result.pointAnchor = true;
		break;
	case PopupAnchorKind::PointerFollow:
		result.attachTo = CLAY_ATTACH_TO_ROOT;
		result.bounds = Clay_BoundingBox{
			.x = state.pointerPosition.x,
			.y = state.pointerPosition.y,
		};
		result.valid = true;
		result.hasGeometry = true;
		result.pointAnchor = true;
		break;
	case PopupAnchorKind::Position:
		result.attachTo = CLAY_ATTACH_TO_ROOT;
		result.bounds = Clay_BoundingBox{
			.x = anchor.coordinate.x,
			.y = anchor.coordinate.y,
		};
		result.valid = true;
		result.hasGeometry = true;
		result.pointAnchor = true;
		break;
	case PopupAnchorKind::Viewport:
		result.attachTo = CLAY_ATTACH_TO_ROOT;
		result.bounds = Clay_BoundingBox{
			.x = 0.0f,
			.y = 0.0f,
			.width = state.viewport.width,
			.height = state.viewport.height,
		};
		result.valid = true;
		result.hasGeometry = true;
		break;
	}
	return result;
}

Clay_FloatingElementConfig makeFloating(
	const ResolvedAnchor& anchor,
	const PopupPlacement& placement,
	int16_t zIndex,
	Clay_PointerCaptureMode pointerCaptureMode,
	Clay_FloatingClipToElement clipTo) noexcept {
	Clay_FloatingElementConfig floating{};
	floating.offset = placement.offset;
	floating.parentId = anchor.parentId.id;
	floating.zIndex = zIndex;
	floating.attachPoints = Clay_FloatingAttachPoints{
		.element = FlowUi::toClayAttachment(placement.popupPoint),
		.parent = FlowUi::toClayAttachment(placement.anchorPoint),
	};
	floating.pointerCaptureMode = pointerCaptureMode;
	floating.attachTo = anchor.attachTo;
	floating.clipTo = clipTo;

	if (anchor.pointAnchor) {
		floating.offset.x += anchor.bounds.x;
		floating.offset.y += anchor.bounds.y;
		floating.attachPoints.parent = CLAY_ATTACH_POINT_LEFT_TOP;
	}
	return floating;
}

Clay_FloatingElementConfig makeMeasurementFloating(
	const ResolvedAnchor& anchor,
	const PopupPlacement& placement,
	int16_t zIndex,
	const PopupManagerState& state) noexcept {
	Clay_FloatingElementConfig floating = makeFloating(
		anchor,
		placement,
		zIndex,
		CLAY_POINTER_CAPTURE_MODE_PASSTHROUGH,
		CLAY_CLIP_TO_NONE);
	floating.offset.x += state.viewport.width + 4096.0f;
	floating.offset.y += state.viewport.height + 4096.0f;
	return floating;
}

} // namespace

namespace FlowUi {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void PopupManager::appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
	if (!storage_ || stateHandle_ == 0u) return;
	try {
		const auto& current = state();
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::popups_committed_records,
			current.committedRecords, current.capacity_demand, window_);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::popups_working_records,
			current.workingRecords, current.capacity_demand, window_);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::popups_submission_lookup,
			current.currentSubmissionByKey, current.capacity_demand, window_);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::popups_stack, current.committedStack,
			current.capacity_demand, window_);
		devSystems::append_capacity_demand(
			sink, FlowUi::detail::InitialCapacityTarget::popups_submissions,
			current.currentSubmissions, current.capacity_demand, window_);
		devSystems::DevContainerMemoryAccumulator memory{};
		memory.addNodeContainer(current.committedRecords);
		memory.addNodeContainer(current.workingRecords);
		memory.add(current.committedStack);
		memory.add(current.nextStack);
		memory.add(current.currentSubmissions);
		memory.addNodeContainer(current.currentSubmissionByKey);
		devSystems::appendManagerSample(sink, devSystems::memory_sources::kPopups.id, memory, window_);
	} catch (...) {}
}
#endif

namespace manager_storage = detail::manager_storage;
namespace storage = detail::storage;

void PopupManager::init(storage::StorageBinding& storageBinding, WindowId window,
						const ErrorPolicy& policy) {
	auto& storageSystem = storageBinding.system();
	if (storage_) throw FlowUiException(makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::PopupManagerInitialize));
	const storage::StringId name = storageSystem.intern("flowui.popup.root");
	const storage::ResourceKey key{storage::ResourceDomain::Layout,
								   ResourceKey{"flowui.popup.root"}.value, window};
	const storage::ManagerRecordHandle handle = manager_storage::createState<PopupManagerState>(
		storageSystem, key, storage::ResourceKind::PopupManager, name);
	storage_ = &storageBinding;
	window_ = window;
	stateHandle_ = handle.packed();
	duplicatePolicy_ = policy.duplicatePopup;
	missingAnchorPolicy_ = policy.missingPopupAnchor;
	capacityPolicy_ = policy.popupCapacity;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	state().capacity_demand.bind(storageSystem.memory_demand_control());
#endif
	const auto record_hint =
		std::max(storageSystem.initial_memory_capacity(
					 FlowUi::detail::InitialCapacityTarget::popups_committed_records),
				 storageSystem.initial_memory_capacity(
					 FlowUi::detail::InitialCapacityTarget::popups_working_records));
	detail::reserve_initial_capacity(state().committedRecords, record_hint);
	detail::reserve_initial_capacity(state().workingRecords, record_hint);
	detail::reserve_initial_capacity(
		state().currentSubmissionByKey,
		storageSystem.initial_memory_capacity(
			FlowUi::detail::InitialCapacityTarget::popups_submission_lookup));
	detail::reserve_initial_capacity(
		state().committedStack,
		storageSystem.initial_memory_capacity(FlowUi::detail::InitialCapacityTarget::popups_stack));
	detail::reserve_initial_capacity(
		state().currentSubmissions, storageSystem.initial_memory_capacity(
										FlowUi::detail::InitialCapacityTarget::popups_submissions));
	detail::reserve_initial_capacity(
		state().nextStack,
		storageSystem.initial_memory_capacity(FlowUi::detail::InitialCapacityTarget::popups_stack));
}

void PopupManager::destroy() noexcept {
	if (!storage_) return;
	try {
		const storage::StringId name = storage_->system().intern("flowui.popup.root");
		(void)storage_->system().removeManagerRecord(
			storage::ResourceKey{storage::ResourceDomain::Layout,
								 ResourceKey{"flowui.popup.root"}.value, window_},
			storage::ResourceKind::PopupManager);
	} catch (...) {
	}
	storage_ = nullptr;
	window_ = InvalidWindowId;
	stateHandle_ = 0;
	duplicatePolicy_ = PopupDuplicatePolicy::FirstSubmissionWins;
	missingAnchorPolicy_ = PopupMissingAnchorPolicy::SkipPopup;
	capacityPolicy_ = PopupCapacityPolicy::ClampLayer;
}

#if FLOWUI_CONFIG_DEV_MODE
bool PopupManager::has_open_popups() const noexcept {
	if (!storage_)
		return false;
	try {
		const auto& records = state();
		return std::ranges::any_of(records.committedStack, [&](uint64_t key) {
			const auto found = records.committedRecords.find(key);
			return found != records.committedRecords.end() &&
				   found->second.flags.has_flag(PopupRecordFlag::visible_last_committed) &&
				   !found->second.flags.has_flag(PopupRecordFlag::dismissed);
		});
	} catch (...) {
		return false;
	}
}
#endif

PopupManagerState& PopupManager::state() {
	auto* result = manager_storage::state<PopupManagerState>(
		storage_, storage::ManagerRecordHandle::fromPacked(stateHandle_),
		storage::ResourceKind::PopupManager);
	if (!result) throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::PopupRequest));
	return *result;
}

const PopupManagerState& PopupManager::state() const {
	const auto* result = manager_storage::state<PopupManagerState>(
		storage_, storage::ManagerRecordHandle::fromPacked(stateHandle_),
		storage::ResourceKind::PopupManager);
	if (!result) throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::PopupRequest));
	return *result;
}

void PopupManager::beginFrame(
	const FrameInput& currentInput,
	const FrameInput& previousInput,
	float viewportWidth,
	float viewportHeight,
	const Clay_Vector2* pressPosition) {
	frameError_ = {};
	auto& current = state();
	if (current.flags.has_flag(PopupManagerFlag::frame_active)) {
		throw FlowUiException(makeError(ErrorCode::FrameAlreadyActive, ErrorSite::PopupBeginFrame));
	}
	FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::popups_working_records,
								current.workingRecords.size());
	current.workingRecords.clear();
	current.workingRecords.insert(current.committedRecords.begin(), current.committedRecords.end());
	FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::popups_submissions,
								current.currentSubmissions.size());
	current.currentSubmissions.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::popups_submission_lookup,
								current.currentSubmissionByKey.size());
	current.currentSubmissionByKey.clear();
	current.pointerPosition = Clay_Vector2{currentInput.mouseX, currentInput.mouseY};
	current.viewport = Clay_Dimensions{
		.width = std::max(1.0f, viewportWidth),
		.height = std::max(1.0f, viewportHeight),
	};
	current.nextPopupOffset = 0;
	current.flags.set_flag(PopupManagerFlag::capacity_warning_issued, false);
	current.flags.set_flag(PopupManagerFlag::suppress_all_primary_pointer_this_frame, false);
	current.suppressedAnchorClayIdThisFrame = 0;
	current.flags.set_flag(PopupManagerFlag::frame_active, true);

	bool dismissedAutomatically = false;
	const bool escapePressed = kEscapeKey < currentInput.keyDown.size() &&
		currentInput.keyDown[kEscapeKey] && !previousInput.keyDown[kEscapeKey];
	if (escapePressed) {
		for (auto it = current.committedStack.rbegin(); it != current.committedStack.rend(); ++it) {
			auto recordIt = current.workingRecords.find(*it);
			if (recordIt == current.workingRecords.end() ||
				!recordIt->second.flags.has_flag(PopupRecordFlag::visible_last_committed) ||
				!recordIt->second.flags.has_flag(PopupRecordFlag::dismiss_on_escape)) continue;
			dismissedAutomatically = markDismissed(recordIt->second);
			if (dismissedAutomatically) break;
		}
	}

	if (current.flags.has_flag(PopupManagerFlag::consume_primary_pointer_until_release)) {
		if (currentInput.mouseDown[0]) {
			current.flags.set_flag(PopupManagerFlag::suppress_all_primary_pointer_this_frame, true);
		} else {
			current.flags.set_flag(PopupManagerFlag::consume_primary_pointer_until_release, false);
		}
	}
	if (!dismissedAutomatically && pressPosition) {
		for (auto it = current.committedStack.rbegin(); it != current.committedStack.rend(); ++it) {
			auto recordIt = current.workingRecords.find(*it);
			if (recordIt == current.workingRecords.end()) continue;
			PopupRecord& record = recordIt->second;
			if (!record.flags.has_flag(PopupRecordFlag::visible_last_committed) ||
				!record.flags.has_flag(PopupRecordFlag::has_bounds))
				continue;
			if (containsPoint(record.bounds, pressPosition->x, pressPosition->y))
				break;
			switch (record.outsidePress) {
			case PopupOutsidePressPolicy::Ignore:
				// The topmost popup owns the outside-press decision; do not reach through it.
				return;
			case PopupOutsidePressPolicy::DismissAndConsume:
				if (markDismissed(record)) {
					current.flags.set_flag(
						PopupManagerFlag::consume_primary_pointer_until_release, currentInput.mouseDown[0]);
					current.flags.set_flag(
						PopupManagerFlag::suppress_all_primary_pointer_this_frame, true);
				}
				return;
			case PopupOutsidePressPolicy::DismissAndBlockAnchor:
				if (markDismissed(record)) {
					current.suppressedAnchorClayIdThisFrame = record.anchorClayId;
				}
				return;
			}
		}
	}
}

bool PopupManager::suppressesAllPrimaryPointerInput() const {
	return state().flags.has_flag(PopupManagerFlag::suppress_all_primary_pointer_this_frame);
}

uint32_t PopupManager::suppressedAnchorClayId() const {
	return state().suppressedAnchorClayIdThisFrame;
}

Result<PopupFrame> PopupManager::request(FlowElementID popupId, const PopupRequest& requestValue) noexcept try {
	return requestImpl(popupId.value, requestValue);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	return unexpectedError(error);
}

Result<PopupFrame> PopupManager::request(GlobalFlowID popupId, const PopupRequest& requestValue) noexcept try {
	return requestImpl(popupId.value, requestValue);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	return unexpectedError(error);
}

Result<PopupFrame> PopupManager::request(FlowElementPartID popupId, const PopupRequest& requestValue) noexcept try {
	return requestImpl(popupId.value, requestValue);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	return unexpectedError(error);
}

Result<PopupFrame> PopupManager::requestImpl(uint64_t popupKey, const PopupRequest& requestValue) {
	auto& current = state();
	if (!current.flags.has_flag(PopupManagerFlag::frame_active)) {
		return unexpectedError(makeError(ErrorCode::PopupFrameInactive, ErrorSite::PopupRequest));
	}
	if (popupKey == 0) return {};

	if (const auto duplicate = current.currentSubmissionByKey.find(popupKey);
		duplicate != current.currentSubmissionByKey.end()) {
		if (duplicatePolicy_ == PopupDuplicatePolicy::RejectDuplicate) {
			return unexpectedError(makeError(
				ErrorCode::PopupDuplicateSubmission, ErrorSite::PopupRequest,
				popupKey));
		}
		detail::reportErrorEvent(ErrorEventView{
			.error = makeError(
				ErrorCode::PopupDuplicateSubmission, ErrorSite::PopupRequest,
				popupKey),
			.kind = ErrorEventKind::Resolved,
			.resolution = ErrorResolution::Rejected,
		});
		return current.currentSubmissions[duplicate->second].frame;
	}

	auto recordIt = current.workingRecords.try_emplace(popupKey).first;
	PopupRecord& record = recordIt->second;
	record.rootId = clayElementId(popupKey);
	record.outsidePress = requestValue.outsidePress;
	record.flags.set_flag(PopupRecordFlag::dismiss_on_escape, requestValue.dismissOnEscape);
	record.submissionOrder = current.nextSubmissionOrder++;

	PopupFrame frame{};
	if (!record.flags.has_flag(PopupRecordFlag::dismissed)) {
		ResolvedAnchor anchor = resolveAnchor(requestValue.anchor, record, current);
		if (!anchor.valid && missingAnchorPolicy_ == PopupMissingAnchorPolicy::AnchorToViewport) {
			anchor = resolveAnchor(PopupAnchor::viewport(), record, current);
		}
		if (anchor.valid) {
			if (current.nextPopupOffset >= kPopupLayerCapacity &&
				capacityPolicy_ == PopupCapacityPolicy::SkipOverflowingPopup) {
				if (!current.flags.has_flag(PopupManagerFlag::capacity_warning_issued)) {
					detail::reportErrorEvent(ErrorEventView{
						.error = makeError(
							ErrorCode::PopupCapacityExceeded, ErrorSite::PopupRequest,
							popupKey, current.nextPopupOffset),
						.kind = ErrorEventKind::Resolved,
						.resolution = ErrorResolution::Skipped,
					});
				}
				current.flags.set_flag(PopupManagerFlag::capacity_warning_issued, true);
			} else {
				record.anchorClayId = anchor.parentId.id;
				const uint32_t offset = std::min(current.nextPopupOffset, kPopupLayerCapacity - 1u);
				if (current.nextPopupOffset < std::numeric_limits<uint32_t>::max()) {
					++current.nextPopupOffset;
				}
				if (offset == kPopupLayerCapacity - 1u &&
					current.nextPopupOffset > kPopupLayerCapacity &&
					!current.flags.has_flag(PopupManagerFlag::capacity_warning_issued)) {
					detail::reportErrorEvent(ErrorEventView{
						.error = makeError(
							ErrorCode::PopupCapacityExceeded, ErrorSite::PopupRequest,
							popupKey, current.nextPopupOffset),
						.kind = ErrorEventKind::Resolved,
						.resolution = ErrorResolution::UsedFallback,
					});
					current.flags.set_flag(PopupManagerFlag::capacity_warning_issued, true);
				}
				record.zIndex = static_cast<int16_t>(
					kPopupLayerBase[layerIndex(requestValue.layer)] + offset);

				const bool hasMeasuredSize = record.flags.has_flag(PopupRecordFlag::measured);
				const bool hasExpectedSize = validExpectedSize(requestValue.expectedSize);
				const bool hasKnownSize = hasMeasuredSize || hasExpectedSize;
				const Clay_Dimensions knownSize = hasMeasuredSize
					? record.measuredSize
					: (hasExpectedSize ? *requestValue.expectedSize : Clay_Dimensions{});

				if (!hasKnownSize &&
					requestValue.firstFrame == PopupFirstFramePolicy::DeferUntilMeasured) {
					frame.measureOnly = true;
					frame.floating = makeMeasurementFloating(
						anchor, requestValue.placement, record.zIndex, current);
				} else {
					PopupPlacement placement = requestValue.placement;
					if (hasKnownSize && anchor.hasGeometry) {
						const Clay_BoundingBox viewport{
							.x = 0.0f,
							.y = 0.0f,
							.width = current.viewport.width,
							.height = current.viewport.height,
						};
						placement = resolveOverflow(
							placement, requestValue.overflow, anchor.bounds, knownSize, viewport);
					}
					frame.visible = true;
					frame.floating = makeFloating(
						anchor,
						placement,
						record.zIndex,
						requestValue.pointerCaptureMode,
						requestValue.clipTo);
				}
			}
		} else if (missingAnchorPolicy_ == PopupMissingAnchorPolicy::SkipPopup) {
			record.flags.set_flag(PopupRecordFlag::measured, false);
			record.flags.set_flag(PopupRecordFlag::has_bounds, false);
			detail::reportErrorEvent(ErrorEventView{
				.error = makeError(
					ErrorCode::PopupAnchorNotFound, ErrorSite::PopupResolveAnchor,
					popupKey, requestValue.anchor.elementValue),
				.kind = ErrorEventKind::Resolved,
				.resolution = ErrorResolution::Skipped,
			});
		} else if (!anchor.valid && requestValue.anchor.kind == PopupAnchorKind::Element) {
			detail::reportErrorEvent(ErrorEventView{
				.error = makeError(
					ErrorCode::PopupAnchorNotFound, ErrorSite::PopupResolveAnchor,
					popupKey, requestValue.anchor.elementValue),
				.kind = ErrorEventKind::Resolved,
				.resolution = ErrorResolution::Skipped,
			});
		}
	}

	const size_t submissionIndex = current.currentSubmissions.size();
	current.currentSubmissions.push_back(manager_storage::PopupSubmission{
		.key = popupKey,
		.frame = frame,
	});
	current.currentSubmissionByKey.emplace(popupKey, submissionIndex);
	return frame;
}

void PopupManager::dismiss(FlowElementID popupId) try {
	dismissImpl(popupId.value);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	throw;
}
void PopupManager::dismiss(GlobalFlowID popupId) try {
	dismissImpl(popupId.value);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	throw;
}
void PopupManager::dismiss(FlowElementPartID popupId) try {
	dismissImpl(popupId.value);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	throw;
}

void PopupManager::dismissImpl(uint64_t popupKey) {
	if (popupKey == 0) return;
	auto& current = state();
	auto& records = current.flags.has_flag(PopupManagerFlag::frame_active)
		? current.workingRecords : current.committedRecords;
	const auto found = records.find(popupKey);
	PopupRecord replacement = found == records.end() ? PopupRecord{} : found->second;
	if (!markDismissed(replacement)) return;
	if (!current.flags.has_flag(PopupManagerFlag::frame_active))
		storage_->system().noteManagerMutation(window_);
	records.insert_or_assign(popupKey, replacement);

	if (current.flags.has_flag(PopupManagerFlag::frame_active)) {
		if (const auto submission = current.currentSubmissionByKey.find(popupKey);
			submission != current.currentSubmissionByKey.end()) {
			PopupFrame& frame = current.currentSubmissions[submission->second].frame;
			frame.visible = false;
			frame.measureOnly = false;
		}
	}
}

bool PopupManager::consumeDismissed(FlowElementID popupId) try {
	return consumeDismissedImpl(popupId.value);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	throw;
}

bool PopupManager::consumeDismissed(GlobalFlowID popupId) try {
	return consumeDismissedImpl(popupId.value);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	throw;
}

bool PopupManager::consumeDismissed(FlowElementPartID popupId) try {
	return consumeDismissedImpl(popupId.value);
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::PopupRequest);
	if (!frameError_) frameError_ = error;
	throw;
}

bool PopupManager::consumeDismissedImpl(uint64_t popupKey) {
	if (popupKey == 0) return false;
	auto& current = state();
	auto& records = current.flags.has_flag(PopupManagerFlag::frame_active)
		? current.workingRecords : current.committedRecords;
	const auto record = records.find(popupKey);
	if (record == records.end() ||
		!record->second.flags.has_flag(PopupRecordFlag::dismissal_pending))
		return false;
	if (!current.flags.has_flag(PopupManagerFlag::frame_active))
		storage_->system().noteManagerMutation(window_);
	record->second.flags.set_flag(PopupRecordFlag::dismissal_pending, false);
	return true;
}

void PopupManager::endFrame() {
	auto& current = state();
	if (!current.flags.has_flag(PopupManagerFlag::frame_active)) return;

	auto& nextStack = current.nextStack;
	nextStack.clear();
	for (const manager_storage::PopupSubmission& submission : current.currentSubmissions) {
		auto recordIt = current.workingRecords.find(submission.key);
		if (recordIt == current.workingRecords.end()) continue;
		PopupRecord& record = recordIt->second;
		record.flags.set_flag(PopupRecordFlag::visible_last_committed, false);
		record.flags.set_flag(PopupRecordFlag::has_bounds, false);
		if (!submission.frame.visible && !submission.frame.measureOnly) continue;

		const Clay_ElementData elementData = Clay_GetElementData(record.rootId);
		if (!elementData.found) continue;
		record.measuredSize = Clay_Dimensions{
			.width = std::max(0.0f, elementData.boundingBox.width),
			.height = std::max(0.0f, elementData.boundingBox.height),
		};
		record.flags.set_flag(PopupRecordFlag::measured, true);
		if (!submission.frame.visible) continue;
		record.bounds = elementData.boundingBox;
		record.flags.set_flag(PopupRecordFlag::has_bounds, true);
		record.flags.set_flag(PopupRecordFlag::visible_last_committed, true);
		nextStack.push_back(submission.key);
	}

	FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::popups_working_records,
								current.workingRecords.size());
	for (auto it = current.workingRecords.begin(); it != current.workingRecords.end();) {
		if (!current.currentSubmissionByKey.contains(it->first)) {
			it = current.workingRecords.erase(it);
		} else {
			++it;
		}
	}

	std::stable_sort(nextStack.begin(), nextStack.end(), [&](uint64_t lhs, uint64_t rhs) {
		const PopupRecord& left = current.workingRecords.at(lhs);
		const PopupRecord& right = current.workingRecords.at(rhs);
		if (left.zIndex != right.zIndex) return left.zIndex < right.zIndex;
		return left.submissionOrder < right.submissionOrder;
	});

	FLOWUI_MEMORY_DEMAND_RECORD(
		current.capacity_demand, FlowUi::detail::InitialCapacityTarget::popups_committed_records,
		std::max(current.committedRecords.size(), current.workingRecords.size()));
	FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::popups_stack,
								std::max(current.committedStack.size(), nextStack.size()));
	storage_->system().noteManagerMutation(window_);
	current.committedRecords.swap(current.workingRecords);
	current.committedStack.swap(nextStack);
	FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::popups_working_records,
								current.workingRecords.size());
	current.workingRecords.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::popups_submissions,
								current.currentSubmissions.size());
	current.currentSubmissions.clear();
	FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
								FlowUi::detail::InitialCapacityTarget::popups_submission_lookup,
								current.currentSubmissionByKey.size());
	current.currentSubmissionByKey.clear();
	current.flags.set_flag(PopupManagerFlag::frame_active, false);
}

void PopupManager::suspendInteraction() noexcept {
	if (!storage_)
		return;
	auto* current = manager_storage::state<PopupManagerState>(
		storage_, storage::ManagerRecordHandle::fromPacked(stateHandle_),
		storage::ResourceKind::PopupManager);
	if (current) {
		current->flags.set_flag(PopupManagerFlag::consume_primary_pointer_until_release, false);
		current->flags.set_flag(PopupManagerFlag::suppress_all_primary_pointer_this_frame, false);
		current->suppressedAnchorClayIdThisFrame = 0;
	}
}

void PopupManager::cancelFrame() noexcept {
	if (!storage_) return;
	try {
		auto& current = state();
		FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
									FlowUi::detail::InitialCapacityTarget::popups_working_records,
									current.workingRecords.size());
		current.workingRecords.clear();
		FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
									FlowUi::detail::InitialCapacityTarget::popups_submissions,
									current.currentSubmissions.size());
		current.currentSubmissions.clear();
		FLOWUI_MEMORY_DEMAND_RECORD(current.capacity_demand,
									FlowUi::detail::InitialCapacityTarget::popups_submission_lookup,
									current.currentSubmissionByKey.size());
		current.currentSubmissionByKey.clear();
		current.flags.set_flag(PopupManagerFlag::frame_active, false);
		current.nextPopupOffset = 0;
		current.flags.set_flag(PopupManagerFlag::capacity_warning_issued, false);
	} catch (...) {
	}
}

} // namespace FlowUi
