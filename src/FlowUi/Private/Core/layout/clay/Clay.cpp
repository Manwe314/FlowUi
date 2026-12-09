#define CLAY_IMPLEMENTATION
#include "clay.h"

#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Private/Core/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/managers/viewports/ViewportFrameInput.hpp"

namespace FlowUi::detail::viewport_input {
namespace {

[[nodiscard]] ViewportRect viewportRect(Clay_BoundingBox bounds) noexcept {
	return {bounds.x, bounds.y, bounds.width, bounds.height};
}

[[nodiscard]] bool skipsPointerInteraction(const Clay_Context& context,
										   const Clay_LayoutElement& element) noexcept {
	if (element.isTextElement || !element.config.transition.handler)
		return false;
	for (int32_t index = 0; index < context.transitionDatas.length; ++index) {
		const auto& data = context.transitionDatas.internalArray[index];
		if (data.elementId != element.id)
			continue;
		const auto handling = element.config.transition.interactionHandling;
		if (handling == CLAY_TRANSITION_DISABLE_INTERACTIONS_WHILE_TRANSITIONING_POSITION)
			return data.state == CLAY_TRANSITION_STATE_EXITING ||
				   data.state == CLAY_TRANSITION_STATE_ENTERING ||
				   ((data.activeProperties & CLAY_TRANSITION_PROPERTY_POSITION) &&
					data.state == CLAY_TRANSITION_STATE_TRANSITIONING);
		return handling == CLAY_TRANSITION_ALLOW_INTERACTIONS_WHILE_TRANSITIONING_POSITION &&
			   data.state == CLAY_TRANSITION_STATE_EXITING;
	}
	return false;
}

} // namespace

Status captureClayHits(ClayHitSnapshot& destination, std::vector<int32_t>& traversal) noexcept try {
	destination.regions.clear();
	destination.roots.clear();
	auto* context = Clay_GetCurrentContext();
	if (!context || context->booleanWarnings.maxElementsExceeded)
		return unexpectedError(makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare));
	const auto invalid = []() noexcept {
		return unexpectedError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::ViewportPrepare));
	};
	const auto validIndex = [context](int32_t index) noexcept {
		return index >= 0 && index < context->layoutElements.length;
	};
	const auto elementCount = static_cast<size_t>(context->layoutElements.length);
	destination.regions.reserve(elementCount);
	destination.roots.reserve(static_cast<size_t>(context->layoutElementTreeRoots.length));
	traversal.reserve(elementCount);
	for (int32_t rootIndex = 0; rootIndex < context->layoutElementTreeRoots.length; ++rootIndex) {
		const auto& root = context->layoutElementTreeRoots.internalArray[rootIndex];
		if (!validIndex(root.layoutElementIndex))
			return invalid();
		const auto& config = context->layoutElements.internalArray[root.layoutElementIndex].config.floating;
		const size_t first = destination.regions.size();
		traversal.clear();
		traversal.emplace_back(root.layoutElementIndex);
		while (!traversal.empty()) {
			const int32_t index = traversal.back();
			traversal.pop_back();
			if (!validIndex(index) || index >= context->layoutElementClipElementIds.length)
				return invalid();
			const auto& element = context->layoutElements.internalArray[index];
			const auto* item = Clay__GetHashMapItem(element.id);
			if (!item || item->generation <= context->generation)
				continue;
			// Clay's root-local traversal stops producing hits once an interaction-disabled
			// transition sets its skip flag. Keep the same root ordering without hover hooks.
			if (skipsPointerInteraction(*context, element))
				break;
			if (destination.regions.size() == elementCount)
				return invalid();
			auto bounds = item->boundingBox;
			bounds.x -= root.pointerOffset.x;
			bounds.y -= root.pointerOffset.y;
			const auto clipId = context->layoutElementClipElementIds.internalArray[index];
			const bool clipped = clipId != 0 && !context->externalScrollHandlingEnabled;
			destination.regions.emplace_back(ClayHitRegion{
				.bounds = viewportRect(bounds),
				.clip = clipped ? viewportRect(Clay__GetEffectiveClipBoundingBox(clipId)) : ViewportRect{},
				.occurrence = element.id,
				.clipped = clipped});
			for (int32_t childIndex = element.children.length; childIndex > 0; --childIndex) {
				if (traversal.size() == elementCount)
					return invalid();
				traversal.emplace_back(element.children.elements[childIndex - 1]);
			}
		}
		destination.roots.emplace_back(ClayHitRoot{
			.first = first,
			.count = destination.regions.size() - first,
			.captures = config.attachTo != CLAY_ATTACH_TO_NONE &&
						config.pointerCaptureMode == CLAY_POINTER_CAPTURE_MODE_CAPTURE});
	}
	return {};
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
}

} // namespace FlowUi::detail::viewport_input

#if FLOW_UI_DEV_MODE && FLOW_UI_DEV_CAPTURE_CLAY
#include "FlowUi/Private/Core/layout/clay/ClayDevTreeBridge.hpp"

namespace FlowUi::detail {

uint32_t clayDevLayoutElementCount(const Clay_Context& context) noexcept {
	return context.layoutElements.length > 0
		? static_cast<uint32_t>(context.layoutElements.length) : 0u;
}

uint32_t clayDevTreeRootCount(const Clay_Context& context) noexcept {
	return context.layoutElementTreeRoots.length > 0
		? static_cast<uint32_t>(context.layoutElementTreeRoots.length) : 0u;
}

ClayDevVisitResult clayDevVisitTrees(
	const Clay_Context& context,
	std::span<ClayDevTraversalEntry> scratch,
	void* userData,
	ClayDevTreeVisitor visitor) noexcept {
	if (Clay_GetCurrentContext() != &context) return ClayDevVisitResult::WrongCurrentContext;
	if (scratch.size() < static_cast<size_t>(context.layoutElements.length)) {
		return ClayDevVisitResult::ScratchTooSmall;
	}

	for (int32_t rootIndex = 0; rootIndex < context.layoutElementTreeRoots.length; ++rootIndex) {
		const Clay__LayoutElementTreeRoot& root = context.layoutElementTreeRoots.internalArray[rootIndex];
		if (root.layoutElementIndex < 0 || root.layoutElementIndex >= context.layoutElements.length) {
			return ClayDevVisitResult::InvalidClayIndex;
		}
		const ClayDevRootView rootView{
			.layoutElementIndex = root.layoutElementIndex,
			.parentId = root.parentId,
			.clipElementId = root.clipElementId,
			.zIndex = root.zIndex,
			.paintOrder = static_cast<uint32_t>(rootIndex),
		};
		if (visitor.onRoot && !visitor.onRoot(userData, rootView)) {
			return ClayDevVisitResult::VisitorStopped;
		}

		size_t stackSize = 0;
		scratch[stackSize++] = {
			.layoutElementIndex = root.layoutElementIndex,
			.parentLayoutElementIndex = -1,
			.rootPaintOrder = static_cast<uint32_t>(rootIndex),
			.depthWithinRoot = 0,
		};
		while (stackSize > 0) {
			const ClayDevTraversalEntry entry = scratch[--stackSize];
			if (entry.layoutElementIndex < 0 ||
				entry.layoutElementIndex >= context.layoutElements.length) {
				return ClayDevVisitResult::InvalidClayIndex;
			}
			const Clay_LayoutElement& element =
				context.layoutElements.internalArray[entry.layoutElementIndex];
			ClayDevElementView view{
				.layoutElementIndex = entry.layoutElementIndex,
				.parentLayoutElementIndex = entry.parentLayoutElementIndex,
				.rootPaintOrder = entry.rootPaintOrder,
				.depthWithinRoot = entry.depthWithinRoot,
				.id = element.id,
				.dimensions = element.dimensions,
				.minDimensions = element.minDimensions,
			};
			view.flags.set_flag(ClayDevElementFlag::is_text, element.isTextElement);
			view.flags.set_flag(ClayDevElementFlag::exiting, element.exiting);
			if (entry.layoutElementIndex < context.layoutElementIdStrings.length) {
				view.idString = context.layoutElementIdStrings.internalArray[entry.layoutElementIndex];
			}
			if (entry.layoutElementIndex < context.layoutElementClipElementIds.length) {
				view.clipElementId = static_cast<uint32_t>(
					context.layoutElementClipElementIds.internalArray[entry.layoutElementIndex]);
			}
			Clay_LayoutElementHashMapItem* hashItem = Clay__GetHashMapItem(element.id);
			if (hashItem && hashItem->layoutElement) {
				view.bounds = hashItem->boundingBox;
				view.flags.set_flag(ClayDevElementFlag::bounds_available, true);
			}
			if (element.isTextElement) {
				view.textConfig = element.textConfig;
				view.text = element.textElementData.text;
				view.unwrappedTextDimensions = element.textElementData.preferredDimensions;
				view.wrappedLineCount = element.textElementData.wrappedLines.length > 0
					? static_cast<uint32_t>(element.textElementData.wrappedLines.length) : 0u;
			} else {
				view.declaration = element.config;
			}
			if (visitor.onElement && !visitor.onElement(userData, view)) {
				return ClayDevVisitResult::VisitorStopped;
			}
			for (int32_t child = element.children.length - 1; child >= 0; --child) {
				if (stackSize >= scratch.size()) return ClayDevVisitResult::ScratchTooSmall;
				const int32_t childIndex = element.children.elements[child];
				if (childIndex < 0 || childIndex >= context.layoutElements.length) {
					return ClayDevVisitResult::InvalidClayIndex;
				}
				scratch[stackSize++] = {
					.layoutElementIndex = childIndex,
					.parentLayoutElementIndex = entry.layoutElementIndex,
					.rootPaintOrder = entry.rootPaintOrder,
					.depthWithinRoot = entry.depthWithinRoot + 1u,
				};
			}
		}
	}
	return ClayDevVisitResult::Complete;
}

} // namespace FlowUi::detail
#endif
