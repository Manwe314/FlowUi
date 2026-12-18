#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Runtime/windows/WindowPlatformServices.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"
#include "devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.hpp"
#include "devSystems/devInterface/Performance/Workbench/DevTimelineViewport.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <limits>

#if FLOWUI_CONFIG_DEV_MODE
#include <charconv>
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"
#endif
#include "FlowUi/Public/Core/Service/managers/FontManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ElementManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ThemeManager.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ManagerStateAccess.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/UserInterface/UiManagerState.hpp"
#include "FlowUi/Private/Core/UserInterface/inputFields/InputFieldManagerState.hpp"
#include "FlowUi/Private/Core/UserInterface/text/TextLayoutService.hpp"

namespace {

constexpr float kPointsPerInch = 72.0f;

#if FLOWUI_CONFIG_DEV_MODE
void reportDevTreeDiagnostics(
	const FlowUi::devSystems::tooling::DevTreeCapture& capture) noexcept {
	using namespace FlowUi;
	static constexpr auto source =
		devSystems::makeDevErrorSource("flowui.dev_tree.capture_contract");
	if (capture.lastFinishFailed()) {
		devSystems::recordGlobalDevDiagnostic(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::UiManagerEndFrame),
			source,
			"DevTreeCapture could not traverse the completed Clay forest; the prior snapshot was retained.");
		return;
	}
	for (const devSystems::tooling::DevTreeDiagnostic& diagnostic :
		capture.current().diagnostics) {
		const bool internalFailure =
			diagnostic.code == devSystems::tooling::DevTreeDiagnosticCode::FlowCaptureUnbalanced
#if FLOWUI_CONFIG_DEV_CAPTURE_CLAY
			|| diagnostic.code == devSystems::tooling::DevTreeDiagnosticCode::ClayBridgeTraversalFailed
#endif
			;
		devSystems::recordGlobalDevDiagnostic(
			makeError(
				internalFailure ? ErrorCode::InternalInvariantBroken : ErrorCode::ElementDefinitionConflict,
				ErrorSite::UiManagerEndFrame,
				diagnostic.expected,
				diagnostic.observed),
			source,
			"The completed developer UI tree contains a Flow/Clay capture contract violation.");
	}
}
#endif

} // namespace

namespace FlowUi
{

	namespace manager_storage = detail::manager_storage;
	namespace key_storage = detail::managerStorage;
	namespace storage = detail::storage;

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	void UiManager::appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
		if (!state_) return;
		try {
			devSystems::DevContainerMemoryAccumulator memory{};
			memory.add(state_->constructedElementStack);
			memory.add(state_->frameInputForCurrentLayout.text);
			memory.add(state_->previousFrameInputForCurrentLayout.text);
			memory.liveBytes += state_->flowScopes.depth() * sizeof(FlowElementID);
			memory.capacityBytes += state_->flowScopes.capacity() * sizeof(FlowElementID);
			memory.objectCount += state_->flowScopes.depth();
			memory.capacityCount += state_->flowScopes.capacity();
			const auto observeInteraction = [&memory](const InteractionSnapshot& snapshot) noexcept {
				memory.add(snapshot.hoveredElementIds);
				memory.add(snapshot.pressedElementIds);
				memory.add(snapshot.heldElementIds);
				memory.add(snapshot.releasedElementIds);
				memory.add(snapshot.primaryPositions);
			};
			observeInteraction(state_->currentInteractionSnapshot);
			observeInteraction(state_->previousInteractionSnapshot);
			state_->pointer.accumulateDevMemory(memory);
			devSystems::append_capacity_demand(
				sink, FlowUi::detail::InitialCapacityTarget::ui_constructed_depth,
				state_->constructedElementStack, state_->capacity_demand, window_);
			(void)sink.append(devSystems::MemoryValueSample{
				.source = FlowUi::detail::initial_capacity_definitions
							  [static_cast<size_t>(
								   FlowUi::detail::InitialCapacityTarget::ui_flow_scope_depth)]
								  .id(),
				.window = window_,
				.objectCount = state_->flowScopes.consume_demand(),
				.capacityCount = state_->flowScopes.capacity(),
				.flags = devSystems::MemorySampleFlag::TuningAggregate,
				.value_fields = uint16_t(devSystems::MemoryValueField::Objects) |
								uint16_t(devSystems::MemoryValueField::Capacity)});
			(void)sink.append(devSystems::MemoryValueSample{
				.source =
					FlowUi::detail::initial_capacity_definitions
						[static_cast<size_t>(FlowUi::detail::InitialCapacityTarget::ui_text_cache)]
							.id(),
				.window = window_,
				.objectCount = state_->textLayoutService.consume_entry_demand(),
				.capacityCount = state_->textLayoutService.cache_entry_capacity(),
				.flags = devSystems::MemorySampleFlag::TuningAggregate,
				.value_fields = uint16_t(devSystems::MemoryValueField::Objects) |
								uint16_t(devSystems::MemoryValueField::Capacity)});
			state_->capacity_demand.record(
				FlowUi::detail::InitialCapacityTarget::ui_hovered_element_ids,
				state_->previousInteractionSnapshot.hoveredElementIds.size());
			devSystems::append_capacity_demand(
				sink, FlowUi::detail::InitialCapacityTarget::ui_hovered_element_ids,
				state_->currentInteractionSnapshot.hoveredElementIds, state_->capacity_demand,
				window_);
			state_->capacity_demand.record(
				FlowUi::detail::InitialCapacityTarget::ui_pressed_element_ids,
				state_->previousInteractionSnapshot.pressedElementIds.size());
			devSystems::append_capacity_demand(
				sink, FlowUi::detail::InitialCapacityTarget::ui_pressed_element_ids,
				state_->currentInteractionSnapshot.pressedElementIds, state_->capacity_demand,
				window_);
			state_->capacity_demand.record(
				FlowUi::detail::InitialCapacityTarget::ui_held_element_ids,
				state_->previousInteractionSnapshot.heldElementIds.size());
			devSystems::append_capacity_demand(
				sink, FlowUi::detail::InitialCapacityTarget::ui_held_element_ids,
				state_->currentInteractionSnapshot.heldElementIds, state_->capacity_demand,
				window_);
			state_->capacity_demand.record(
				FlowUi::detail::InitialCapacityTarget::ui_released_element_ids,
				state_->previousInteractionSnapshot.releasedElementIds.size());
			devSystems::append_capacity_demand(
				sink, FlowUi::detail::InitialCapacityTarget::ui_released_element_ids,
				state_->currentInteractionSnapshot.releasedElementIds, state_->capacity_demand,
				window_);

			memory.liveBytes += state_->textLayoutService.retainedLayoutBytes();
			memory.capacityBytes += state_->textLayoutService.cache_backing_bytes();
			memory.objectCount += state_->textLayoutService.cacheEntryCount();
			memory.capacityCount += state_->textLayoutService.cache_entry_capacity();
			memory.liveBytes += state_->flowRootIdTracker.retainedBytesForDev();
			memory.capacityBytes += state_->flowRootIdTracker.retainedBytesForDev();
			memory.liveBytes += state_->clayBridgeIdTracker.retainedBytesForDev();
			memory.capacityBytes += state_->clayBridgeIdTracker.retainedBytesForDev();
			devSystems::appendManagerSample(
				sink, devSystems::memory_sources::kUiLayout.id, memory, window_);

#if FLOWUI_CONFIG_DEV_MODE
			if (memory_history_controller_) {
				const auto bytes = memory_history_controller_->capacity_bytes();
				(void)sink.append(devSystems::MemoryValueSample{
					.source = devSystems::memory_sources::kMemoryWorkbench.id,
					.window = window_,
					.backingAllocatedBytes = bytes,
					.flags = devSystems::MemorySampleFlag::Estimate,
					.value_fields = uint16_t(devSystems::MemoryValueField::Backing)});
			}
#endif
			state_->devTreeCapture.appendDevMemorySamples(sink);
			inputFieldManager_.appendDevMemorySamples(sink);
			popupManager_.appendDevMemorySamples(sink);
			shortcutManager_.appendDevMemorySamples(sink);
		} catch (...) {}
	}
#endif

	void UiManager::initStorage(storage::StorageBinding& storageBinding, WindowId window,
								const AppConfig& config) {
		auto& storageSystem = storageBinding.system();
		if (storage_) throw FlowUiException(makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::UiManagerInitialize));
		const storage::StringId name = storageSystem.intern("flowui.ui.root");
		const storage::ResourceKey key{storage::ResourceDomain::Layout,
									   ResourceKey{"flowui.ui.root"}.value, window};
		const storage::ManagerRecordHandle handle = manager_storage::createState<manager_storage::UiManagerState>(
			storageSystem, key, storage::ResourceKind::UiContext, name,
			std::ref(storageSystem), window, config);
		storage_ = &storageBinding;
		window_ = window;
		stateHandle_ = handle.packed();
		state_ = manager_storage::state<manager_storage::UiManagerState>(
			storage_, handle, storage::ResourceKind::UiContext);
		if (!state_) throw FlowUiException(makeError(ErrorCode::ResourcePublicationFailed, ErrorSite::UiManagerInitialize));

		Clay_SetCurrentContext(state_->clayContext);
		Clay_SetMeasureTextFunction(
			+[](Clay_StringSlice text, Clay_TextElementConfig* config, void* userData) noexcept -> Clay_Dimensions {
				const auto* uiManager = static_cast<const UiManager*>(userData);
				if (!uiManager) {
					return Clay_Dimensions{ 0.0f, 0.0f };
				}
				try {
					return uiManager->measureText(text, config);
				} catch (...) {
					uiManager->recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerRender));
					return {};
				}
			},
			this);
		try {
			inputFieldManager_.init(storageBinding, window, state_->inputManagerConfig,
									state_->pointsToPixelsScale, state_->textLayoutService);
			inputFieldManager_.setPlatformServices(platformServices_);
		} catch (...) {
			destroyStorage();
			throw;
		}
		try {
			popupManager_.init(storageBinding, window, config.errors.policy);
		} catch (...) {
			destroyStorage();
			throw;
		}
		try {
			shortcutManager_.init(storageBinding, window);
			const auto shortcut_status =
				shortcutManager_.installDefaultTextShortcuts(config.ui.shortcuts.textEditing);
			if (!shortcut_status)
				throw FlowUiException(shortcut_status.error());
		} catch (...) {
			destroyStorage();
			throw;
		}
	}

	void UiManager::destroyStorage() noexcept {
		setPlatformServices(nullptr);
		shortcutManager_.destroy();
		popupManager_.destroy();
		inputFieldManager_.destroy();
		if (storage_) {
			try {
				const storage::StringId name = storage_->system().intern("flowui.ui.root");
				(void)storage_->system().removeManagerRecord(
					storage::ResourceKey{storage::ResourceDomain::Layout,
										 ResourceKey{"flowui.ui.root"}.value, window_},
					storage::ResourceKind::UiContext);
			} catch (...) {
			}
		}
		state_ = nullptr;
		stateHandle_ = 0;
		elementManager_ = nullptr;
		actionManager_ = nullptr;
		imageManager_ = nullptr;
		iconManager_ = nullptr;
		window_ = InvalidWindowId;
		storage_ = nullptr;
	}

	ElementManager& UiManager::elements() {
		if (!elementManager_) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerAccessElements));
		}
		return *elementManager_;
	}

	const ElementManager& UiManager::elements() const {
		if (!elementManager_) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerAccessElements));
		}
		return *elementManager_;
	}

	ActionManager& UiManager::actions() {
		if (!actionManager_) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerAccessActions));
		}
		return *actionManager_;
	}

	const ActionManager& UiManager::actions() const {
		if (!actionManager_) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerAccessActions));
		}
		return *actionManager_;
	}

	ActionInvocationStatus UiManager::invoke(ActionCall call) {
		return actions().invoke(call, ActionInvocationSource{
			.kind = ActionInvocationSourceKind::UiManager,
			.window = window_,
		});
	}

		Status UiManager::setClipboardText(std::string_view text) const noexcept {
			if (!platformServices_)
				return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowWriteClipboard));
			return platformServices_->setClipboardText(text);
		}

		Result<std::string> UiManager::clipboardText() const noexcept {
			if (!platformServices_)
				return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::WindowReadClipboard));
			return platformServices_->clipboardText();
		}

		bool UiManager::hasClipboardAccess() const noexcept {
			return platformServices_ && platformServices_->hasClipboardAccess();
		}

		Clay_ElementDeclaration UiManager::inputContentElement(const Clay_TextElementConfig& textConfig) const try {
			float lineHeight = static_cast<float>(std::max<uint16_t>(1u, textConfig.fontSize)) * state_->pointsToPixelsScale;
			const detail::text::TextLayoutResult& layout = state_->textLayoutService.layout(
				detail::text::TextLayoutRequest{
					.fontView = &state_->fontView,
					.fontId = static_cast<FontId>(textConfig.fontId),
					.pointsToPixelsScale = state_->pointsToPixelsScale,
					.fontSize = textConfig.fontSize,
					.letterSpacing = static_cast<float>(textConfig.letterSpacing),
				});
			if (layout.success) lineHeight = layout.lineHeight;

			Clay_ElementDeclaration declaration{};
			declaration.layout.sizing = Clay_Sizing{
				.width = CLAY_SIZING_GROW(0),
				.height = CLAY_SIZING_FIXED(std::max(1.0f, lineHeight)),
			};
			return declaration;
		} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::UiManagerRender);
	recordFrameError(error);
	throw;
}

		void UiManager::setPlatformServices(
			detail::platform::WindowPlatformServices* services) noexcept {
			platformServices_ = services;
			if (state_)
				inputFieldManager_.setPlatformServices(services);
		}

		void UiManager::requestCursor(CursorType cursorType, uint8_t priority) noexcept {
			if (priority < state_->cursorPriority) {
				return;
			}
			state_->cursor = cursorType;
			state_->cursorPriority = priority;
		}

		FontId UiManager::resolveFont(FontFamilyId familyId, uint32_t weight, FontStyle style) const noexcept {
			return state_->fontView.resolve(familyId, weight, style);
		}

		FontId UiManager::resolveFont(ResourceKey familyKey, uint32_t weight,
									  FontStyle style) const noexcept {
			const auto normalized = detail::managerStorage::normalizeResourceKey(
				familyKey, ResourceDomain::Font, detail::managerStorage::ResourceScope::AppShared);
			if (!normalized)
				return 0;
			return state_->fontView.resolve(familyKey, weight, style);
		}

		Clay_Dimensions UiManager::measureText(Clay_StringSlice text, Clay_TextElementConfig* config) const {
			if (!config || !text.chars || text.length <= 0) {
				return Clay_Dimensions{ 0.0f, 0.0f };
			}

		const FlowUi::Font::FontFaceData* fontFace = detail::text::resolveFontFace(&state_->fontView, config->fontId);
		if (!fontFace) {
			const float fallbackEmPixels = static_cast<float>(std::max<uint16_t>(1u, config->fontSize)) * state_->pointsToPixelsScale;
			return Clay_Dimensions{
				static_cast<float>(text.length) * fallbackEmPixels * 0.5f,
				fallbackEmPixels,
			};
		}

		const detail::text::TextLayoutResult& layoutResult = state_->textLayoutService.layout(
			detail::text::TextLayoutRequest{
				.text = std::string_view(text.chars, static_cast<size_t>(text.length)),
				.fontView = &state_->fontView,
				.fontId = static_cast<FontId>(config->fontId),
				.pointsToPixelsScale = state_->pointsToPixelsScale,
				.fontSize = config->fontSize,
				.letterSpacing = static_cast<float>(config->letterSpacing),
				.includeGlyphGeometry = false,
			});

		if (!layoutResult.success) {
			return Clay_Dimensions{ 0.0f, 0.0f };
		}

		return Clay_Dimensions{ layoutResult.measuredWidth, layoutResult.lineHeight };
	}

	void UiManager::beginFrame(const storage::FrameToken& frame, const FrameInput& frameInput,
							   const manager_storage::FontFrameView& fontView, float screenWidth,
							   float screenHeight, bool primaryPointerCanceled,
							   const detail::input::InputState* input, float inverseScale,
							   bool suppressPrimary) {
		frameError_ = {};
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_IF(
			devTimingRecorder_, devSystems::TimingCategory::Frame,
			devSystems::TimingZoneRole::Work, "flowui.ui.begin_frame");
#endif
		if (!state_->clayContext) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerBeginFrame));
		}
		state_->activeFrame = frame;
		state_->frameArena =
			storage_->system().frameArena(frame, storage::MemoryClass::FrameTransient);
		state_->fontView = fontView.borrowed();
		inputFieldManager_.setFontFrameView(fontView, state_->pointsToPixelsScale);
		if (!state_->frameArena.context) {
			throw FlowUiException(makeError(ErrorCode::FrameNotReady, ErrorSite::UiManagerBeginFrame));
		}

		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				devTimingRecorder_, devSystems::TimingCategory::Input,
				devSystems::TimingZoneRole::Work, "flowui.ui.interaction_advance");
#endif
			advanceFrameInteractionSnapshots();
		}
		if (primaryPointerCanceled) {
			// Cancellation releases capture without synthesizing an activation on release.
			state_->previousInteractionSnapshot.pressedElementIds.clear();
			state_->previousInteractionSnapshot.heldElementIds.clear();
			state_->previousInteractionSnapshot.releasedElementIds.clear();
			state_->previousInteractionSnapshot.primaryPositions.clear();
			state_->pointer.reset();
			state_->frameInputForCurrentLayout.mouseDown[0] = false;
		}
		state_->pointer.begin(input, inverseScale, suppressPrimary);
		state_->previousFrameInputForCurrentLayout = state_->frameInputForCurrentLayout;
		state_->frameInputForCurrentLayout = frameInput;
		Clay_SetCurrentContext(state_->clayContext);

		const float clampedScreenWidth = std::max(1.0f, screenWidth);
		const float clampedScreenHeight = std::max(1.0f, screenHeight);
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		state_->agentic_layout_dimensions = {clampedScreenWidth, clampedScreenHeight};
#endif
		Clay_SetLayoutDimensions(Clay_Dimensions{clampedScreenWidth, clampedScreenHeight});
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				devTimingRecorder_, devSystems::TimingCategory::Input,
				devSystems::TimingZoneRole::Work, "flowui.popup.begin_frame");
#endif
			const auto press = state_->pointer.firstPress(frameInput);
			popupManager_.beginFrame(
				state_->frameInputForCurrentLayout,
				state_->previousFrameInputForCurrentLayout,
				clampedScreenWidth,
				clampedScreenHeight, press ? &*press : nullptr);
		}
		if (popupManager_.suppressesAllPrimaryPointerInput() || suppressPrimary)
			state_->frameInputForCurrentLayout.mouseDown[0] = false;
		if (frameInput.pointerInside) {
			Clay_SetPointerState({frameInput.mouseX, frameInput.mouseY},
								 state_->frameInputForCurrentLayout.mouseDown[0]);
		} else {
			manager_storage::clearClayPointer();
			state_->frameInputForCurrentLayout.scrollX = 0;
			state_->frameInputForCurrentLayout.scrollY = 0;
		}
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				devTimingRecorder_, devSystems::TimingCategory::Input,
				devSystems::TimingZoneRole::Work, "flowui.input_field.begin_frame");
#endif
			inputFieldManager_.beginFrame(
				state_->frameInputForCurrentLayout,
				state_->previousFrameInputForCurrentLayout,
				popupManager_.suppressedAnchorClayId());
		}
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				devTimingRecorder_, devSystems::TimingCategory::Input,
				devSystems::TimingZoneRole::Work, "flowui.shortcut.begin_frame");
#endif
			shortcutManager_.beginFrame(
				*this, state_->frameInputForCurrentLayout, state_->previousFrameInputForCurrentLayout);
		}
		state_->cursor = CursorType::Arrow;
		state_->cursorPriority = 0;
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				devTimingRecorder_, devSystems::TimingCategory::Layout,
				devSystems::TimingZoneRole::Work, "flowui.layout.scroll_update");
#endif
			bool timeline_scroll = false;
#if FLOWUI_CONFIG_DEV_MODE
			timeline_scroll =
				(timeline_controller_ && timeline_controller_->owns_scroll(frameInput)) ||
				(memory_history_controller_ && memory_history_controller_->owns_scroll(frameInput));
#endif
			Clay_UpdateScrollContainers(false,
										timeline_scroll || !frameInput.pointerInside
											? Clay_Vector2{}
											: Clay_Vector2{frameInput.scrollX, frameInput.scrollY},
										static_cast<float>(frameInput.dt));
		}
		FLOWUI_MEMORY_DEMAND_RECORD(state_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::ui_constructed_depth,
									state_->constructedElementStack.size());
		state_->constructedElementStack.clear();
		state_->flowScopes.beginFrame();
#if FLOWUI_CONFIG_DEV_MODE
		state_->flowRootIdTracker.beginFrame();
		state_->clayBridgeIdTracker.beginFrame();
		++state_->dev_ui_frame_number;
#endif
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_IF(
				devTimingRecorder_, devSystems::TimingCategory::Layout,
				devSystems::TimingZoneRole::Work, "flowui.layout.begin");
#endif
			Clay_BeginLayout();
		}
#if FLOWUI_CONFIG_DEV_MODE
		devInternalScopeDepth_ = 0;
		if (dev_tree_collection_)
			state_->devTreeCapture.beginFrame(
				window_, dev_evidence_frame_ ? dev_evidence_frame_ : state_->dev_ui_frame_number,
				*state_->clayContext, devTimingRecorder_, dev_evidence_tick_,
				state_->dev_ui_frame_number);
		if (devOverrideEngine_) {
			devOverrideEngine_->beginWindowFrame(window_, state_->dev_ui_frame_number);
		}
#endif
	}

	Clay_RenderCommandArray UiManager::endFrame()
	{
		detail::requireApiSuccess(frameStatus());
#if FLOWUI_CONFIG_DEV_MODE
		FLOWUI_DEV_TIMING_ZONE_IF(
			devTimingRecorder_, devSystems::TimingCategory::Frame,
			devSystems::TimingZoneRole::Work, "flowui.ui.end_frame");
#endif
		if (!state_->clayContext) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerEndFrame));
		}

		Clay_SetCurrentContext(state_->clayContext);
		const int32_t autoClosedConstructedElements =
			static_cast<int32_t>(state_->constructedElementStack.size());
		closeConstructedToDepth(0, false, true);
		restoreFlowScope(1);
		if (autoClosedConstructedElements > 0) {
			detail::reportErrorEvent(ErrorEventView{
				.error = makeError(
					ErrorCode::FramePhaseViolation, ErrorSite::UiManagerEndFrame,
					0u, static_cast<std::uint64_t>(autoClosedConstructedElements)),
				.kind = ErrorEventKind::Resolved,
				.resolution = ErrorResolution::UsedFallback,
			});
		}
		Clay_RenderCommandArray renderCommands{};
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_CAPTURE_CLAY
		state_->devTreeCapture.noteAuthoredClayEnd();
#endif
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_IF(
				devTimingRecorder_, devSystems::TimingCategory::Layout,
				devSystems::TimingZoneRole::Work, "flowui.layout.end");
#endif
			renderCommands = Clay_EndLayout(static_cast<float>(state_->frameInputForCurrentLayout.dt));
			detail::requireApiSuccess(frameStatus());
		}
#if FLOWUI_CONFIG_DEV_MODE
		if (dev_tree_collection_) {
			state_->devTreeCapture.finishAfterLayout();
			reportDevTreeDiagnostics(state_->devTreeCapture);
		}
		if (devOverrideEngine_) {
			if (state_->devTreeCapture.lastFinishFailed()) {
				devOverrideEngine_->cancelWindowFrame(window_);
			} else {
				devOverrideEngine_->endWindowFrame(window_);
			}
		}
#endif

		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				devTimingRecorder_, devSystems::TimingCategory::Input,
				devSystems::TimingZoneRole::Work, "flowui.input.interaction_snapshot");
#endif
			const auto& fields = *inputFieldManager_.state_;
			for (const auto& entry : fields.fieldsById) {
				const auto& field = entry.second;
				if (field.lastTouchedEpoch != fields.currentTouchEpoch)
					continue;
				const auto id = field.contentElementId.id && manager_storage::hasPointerElement(
																 field.contentElementId.id)
									? field.contentElementId
									: field.textElementId;
				state_->pointer.declare(id.id, 0,
										{PointerResponse::PassThrough, PointerResponse::Consume},
										manager_storage::PointerInteraction::Declaration::Field);
			}
			state_->pointer.resolve(window_, state_->frameInputForCurrentLayout,
									popupManager_.suppressesAllPrimaryPointerInput(),
									popupManager_.suppressedAnchorClayId(),
									state_->currentInteractionSnapshot);
		}

		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				devTimingRecorder_, devSystems::TimingCategory::Input,
				devSystems::TimingZoneRole::Work, "flowui.input_field.end_frame");
#endif
			renderCommands = inputFieldManager_.endFrame(
				renderCommands, state_->currentInteractionSnapshot, state_->pointer.pressBlocked());
		}
		storage_->system().noteManagerMutation(window_);
		if (!state_->frameInputForCurrentLayout.pointerInside)
			state_->cursor = CursorType::Arrow;
		if (state_->cursor != state_->previousCursor) {
			if (platformServices_) {
				detail::requireApiSuccess(platformServices_->setCursor(state_->cursor));
			}
			state_->previousCursor = state_->cursor;
		}
#if FLOWUI_CONFIG_DEV_MODE
		if (devSchemaRegistry_)
			devSchemaRegistry_->publishPendingAtSafePoint();
		state_->flowRootIdTracker.discardFrame();
		state_->clayBridgeIdTracker.discardFrame();
#endif
		{
#if FLOWUI_CONFIG_DEV_MODE
			FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(
				devTimingRecorder_, devSystems::TimingCategory::Input,
				devSystems::TimingZoneRole::Work, "flowui.popup.end_frame");
#endif
			popupManager_.endFrame();
		}
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		state_->agentic_completed_window_frame = dev_evidence_frame_;
		state_->agentic_completed_app_tick = dev_evidence_tick_;
#endif
		return renderCommands;
	}
	
	char* UiManager::allocBytes(size_t nBytes, size_t align)
	{
		if (!state_ || !state_->activeFrame) {
			throw FlowUiException(makeError(ErrorCode::FramePhaseViolation, ErrorSite::UiManagerRender));
		}
		void* memory = state_->frameArena.allocate(nBytes, align);
		if (!memory) throw FlowUiException(makeError(ErrorCode::FrameCapacityExceeded, ErrorSite::UiManagerRender));
		return static_cast<char*>(memory);
	}
	
	Clay_String UiManager::toClayString(std::string_view s) try {
		const size_t len = s.size();
		if (len > static_cast<size_t>(std::numeric_limits<int32_t>::max()) ||
			len == std::numeric_limits<size_t>::max()) {
			throw FlowUiException(makeError(ErrorCode::FrameCapacityExceeded, ErrorSite::UiManagerRender));
		}
		char* dst = allocBytes(len + 1, alignof(char));
		if (len != 0) std::memcpy(dst, s.data(), len);
		dst[len] = '\0';
		
		Clay_String out;
		out.isStaticallyAllocated = false;
		out.length = static_cast<int32_t>(len);
		out.chars = dst;
		return out;
	} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::UiManagerRender);
	recordFrameError(error);
	throw;
}

	TextureRef* UiManager::imageData(TextureRef textureRef) try {
		if (!textureRef.handle && static_cast<bool>(textureRef.sourceKey)) {
			const TextureFitMode fit = textureRef.fitMode;
			const bool tint = textureRef.tintEnabled;
			if (textureRef.sourceDomain == ResourceDomain::Image && imageManager_) {
				textureRef = detail::requireApiValue(imageManager_->getTexture(textureRef.sourceKey));
			} else if (textureRef.sourceDomain == ResourceDomain::Icon && iconManager_) {
				textureRef = detail::requireApiValue(iconManager_->textureRef(textureRef.sourceKey));
			}
			textureRef.fitMode = fit;
			textureRef.tintEnabled = tint;
		}
		char* dst = allocBytes(sizeof(TextureRef), alignof(TextureRef));
		std::memcpy(dst, &textureRef, sizeof(TextureRef));
		return reinterpret_cast<TextureRef*>(dst);
	} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::UiManagerRender);
	recordFrameError(error);
	throw;
}

Result<TextureRef*> UiManager::typedViewportImageData(
	ViewportImageSource source, const std::type_info& payloadType,
	detail::renderer::ViewportPayloadSource payload, uint32_t occurrence,
	ViewportPresentation presentation) noexcept try {
	const auto texture = viewportManager_
		? viewportManager_->typedTexture(source, payloadType)
		: Result<TextureRef>(unexpectedError(makeError(ErrorCode::ObjectNotInitialized,
																	 ErrorSite::UiManagerRender)));
	if (!texture) {
		recordFrameError(texture.error());
		return unexpectedError(texture.error());
	}
	auto reference = *texture;
	reference.fitMode = presentation.fit;
	auto* frameTexture = imageData(reference);
	const auto declared = viewportManager_->declareTyped(source, payloadType, payload,
		frameTexture, occurrence, presentation);
	if (!declared) {
		recordFrameError(declared.error());
		return unexpectedError(declared.error());
	}
	return frameTexture;
} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::UiManagerRender);
	recordFrameError(error);
	return unexpectedError(error);
}

Status UiManager::supplyViewportPayload(ViewportImageSource source, const std::type_info& payloadType,
										 detail::renderer::ViewportPayloadSource payload) noexcept {
	const auto declared = viewportManager_
		? viewportManager_->declareTyped(source, payloadType, payload, nullptr, 0, {})
		: Status(unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerRender)));
	if (!declared)
		recordFrameError(declared.error());
	return declared;
}

	Clay_ElementId UiManager::toClaySID(std::string_view s) {
		return CLAY_SID(toClayString(s));
	}

	Clay_ElementId UiManager::toClayEID(FlowElementID id) try {
		const uint32_t clayId = FlowIDToClayID(id);
#if FLOWUI_CONFIG_DEV_MODE
		claimClayBridgeForDev(detail::element::toInstanceKey(id), id.debugName);
#endif
		return Clay_ElementId{
			.id = clayId,
			.offset = 0,
			.baseId = clayId,
#if FLOWUI_CONFIG_DEV_MODE
			.stringId = id.debugName.empty() ? Clay_String{} : toClayString(id.debugName),
#else
			.stringId = {},
#endif
		};
	} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::UiManagerRender);
	recordFrameError(error);
	throw;
}

	Clay_ElementId UiManager::toClayEID(GlobalFlowID id) try {
		const uint32_t clayId = FlowIDToClayID(id);
#if FLOWUI_CONFIG_DEV_MODE
		claimClayBridgeForDev(detail::element::toInstanceKey(id), id.debugName);
#endif
		return Clay_ElementId{
			.id = clayId,
			.offset = 0,
			.baseId = clayId,
#if FLOWUI_CONFIG_DEV_MODE
			.stringId = id.debugName.empty() ? Clay_String{} : toClayString(id.debugName),
#else
			.stringId = {},
#endif
		};
	} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::UiManagerRender);
	recordFrameError(error);
	throw;
}

	Clay_ElementId UiManager::toClayEID(FlowElementPartID id) try {
		const uint32_t clayId = FlowIDToClayID(id);
#if FLOWUI_CONFIG_DEV_MODE
		claimClayBridgeForDev(detail::element::toInstanceKey(id), id.debugName);
#endif
		return Clay_ElementId{
			.id = clayId,
			.offset = 0,
			.baseId = clayId,
#if FLOWUI_CONFIG_DEV_MODE
			.stringId = id.debugName.empty() ? Clay_String{} : toClayString(id.debugName),
#else
			.stringId = {},
#endif
		};
	} catch (...) {
	const auto error = detail::currentExceptionError(ErrorSite::UiManagerRender);
	recordFrameError(error);
	throw;
}

void UiManager::registerPointerPolicy(uint32_t clayId, uint64_t identity, PointerPolicy policy,
									  manager_storage::PointerDeclaration kind,
									  bool skipEvents) noexcept try {
	if (!clayId || !state_ || !state_->activeFrame) {
		recordFrameError(makeError(!clayId ? ErrorCode::InvalidElementId : ErrorCode::FrameNotReady,
								   ErrorSite::UiManagerInvokeElement, identity));
		return;
	}
	state_->pointer.declare(clayId, identity, policy, kind, skipEvents);
} catch (...) {
	recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerInvokeElement));
}

void UiManager::setPointerPolicy(Clay_ElementId id, PointerPolicy policy) noexcept {
	registerPointerPolicy(id.id, 0, policy);
}

void UiManager::setPointerPolicy(FlowElementID id, PointerPolicy policy) noexcept {
	registerPointerPolicy(FlowIDToClayID(id), id.value, policy);
}

void UiManager::setPointerPolicy(FlowElementPartID id, PointerPolicy policy) noexcept {
	registerPointerPolicy(FlowIDToClayID(id), id.value, policy);
}

void UiManager::setPointerPolicy(GlobalFlowID id, PointerPolicy policy) noexcept {
	registerPointerPolicy(FlowIDToClayID(id), id.value, policy);
}

	const InteractionSnapshot& UiManager::getPreviousFramesInteraction() const noexcept {
		return state_->previousInteractionSnapshot;
	}
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	const InteractionSnapshot& UiManager::dev_completed_interaction() const noexcept {
		return state_->currentInteractionSnapshot;
	}
	Clay_Dimensions UiManager::dev_layout_dimensions() const noexcept {
		return state_->agentic_layout_dimensions;
	}
	std::uint64_t UiManager::dev_completed_window_frame() const noexcept {
		return state_->agentic_completed_window_frame;
	}
	std::uint64_t UiManager::dev_completed_app_tick() const noexcept {
		return state_->agentic_completed_app_tick;
	}
#endif

	const FrameInput& UiManager::getCurrentFrameInput() const noexcept {
		return state_->frameInputForCurrentLayout;
	}

	const FrameInput& UiManager::getPreviousFrameInput() const noexcept {
		return state_->previousFrameInputForCurrentLayout;
	}

#if FLOWUI_CONFIG_DEV_MODE
	const devSystems::tooling::DevTreeSnapshot& UiManager::devTreeSnapshot() const noexcept {
		return state_->devTreeCapture.current();
	}
	devSystems::tooling::DevTreeCapture& UiManager::devTreeCapture() noexcept {
		return state_->devTreeCapture;
	}
	const devSystems::tooling::DevTreeCapture& UiManager::devTreeCapture() const noexcept {
		return state_->devTreeCapture;
	}
	DevToolsConfig& UiManager::devToolsConfig() noexcept {
		return state_->devToolsConfig;
	}
	const DevToolsConfig& UiManager::devToolsConfig() const noexcept { return state_->devToolsConfig; }

	void UiManager::claimClayBridgeForDev(
		detail::element::ElementInstanceKey instanceId,
		std::string_view debugName) {
		if (!state_ || !instanceId) return;
		const manager_storage::ClayBridgeCollisionForDev* collision =
			state_->clayBridgeIdTracker.claim(
				instanceId,
				detail::element_id::toClayValue(instanceId.value),
				manager_storage::FlowRootClaimSourceForDev{
					.debugPath = std::string(debugName),
					.fileName = "<direct typed Clay bridge>",
				});
		if (!collision) return;
		static constexpr auto source =
			devSystems::makeDevErrorSource("flowui.ui.clay_bridge_collision");
		devSystems::recordGlobalDevDiagnostic(
			makeError(
				ErrorCode::ElementDefinitionConflict,
				ErrorSite::UiManagerDefineElement,
				collision->first.instanceId.value,
				collision->duplicate.instanceId.value),
			source);
	}
#endif





	void UiManager::drawConstructed() try {
		if (!state_ || !state_->clayContext) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerInvokeElement));
		}
		if (state_->constructedElementStack.empty()) {
			throw FlowUiException(makeError(ErrorCode::FramePhaseViolation, ErrorSite::UiManagerInvokeElement));
		}

		Clay_SetCurrentContext(state_->clayContext);
		closeConstructedToDepth(state_->constructedElementStack.size() - 1, false);
	} catch (...) {
		recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerRender));
		throw;
	}

	FlowElementID UiManager::currentFlowScope() const noexcept {
		return state_ ? state_->flowScopes.current() : RootFlowScopeID;
	}

#if FLOWUI_CONFIG_DEV_MODE
	std::string_view UiManager::joinFlowDebugPath(
		std::string_view parent,
		std::string_view child) {
		if (child.empty()) return {};
		const size_t separatorBytes = parent.empty() ? 0 : 1;
		const size_t totalBytes = parent.size() + separatorBytes + child.size();
		char* joined = allocBytes(totalBytes, alignof(char));
		size_t offset = 0;
		if (!parent.empty()) {
			std::memcpy(joined, parent.data(), parent.size());
			offset = parent.size();
			joined[offset++] = '/';
		}
		std::memcpy(joined + offset, child.data(), child.size());
		return std::string_view(joined, totalBytes);
	}

	std::string_view UiManager::indexedFlowDebugName(IndexedElementName name) {
		char indexBuffer[32]{};
		const auto [indexEnd, error] = std::to_chars(
			indexBuffer, indexBuffer + sizeof(indexBuffer), name.index);
		if (error != std::errc{}) {
			detail::terminateForFatalError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::UiManagerDefineElement));
		}
		const size_t indexBytes = static_cast<size_t>(indexEnd - indexBuffer);
		const size_t totalBytes = name.debugName.size() + indexBytes + 2;
		char* formatted = allocBytes(totalBytes, alignof(char));
		size_t offset = 0;
		std::memcpy(formatted, name.debugName.data(), name.debugName.size());
		offset += name.debugName.size();
		formatted[offset++] = '[';
		std::memcpy(formatted + offset, indexBuffer, indexBytes);
		offset += indexBytes;
		formatted[offset] = ']';
		return std::string_view(formatted, totalBytes);
	}

	std::string_view UiManager::automaticFlowDebugName(AutoElementName name) {
		char lineBuffer[16]{};
		char columnBuffer[16]{};
		const auto [lineEnd, lineError] = std::to_chars(
			lineBuffer, lineBuffer + sizeof(lineBuffer), name.line);
		const auto [columnEnd, columnError] = std::to_chars(
			columnBuffer, columnBuffer + sizeof(columnBuffer), name.column);
		if (lineError != std::errc{} || columnError != std::errc{}) {
			detail::terminateForFatalError(makeError(ErrorCode::InternalInvariantBroken, ErrorSite::UiManagerDefineElement));
		}
		constexpr std::string_view prefix = "@auto/";
		const size_t lineBytes = static_cast<size_t>(lineEnd - lineBuffer);
		const size_t columnBytes = static_cast<size_t>(columnEnd - columnBuffer);
		const size_t totalBytes = prefix.size() + name.fileName.size() +
			lineBytes + columnBytes + 2;
		char* formatted = allocBytes(totalBytes, alignof(char));
		size_t offset = 0;
		std::memcpy(formatted + offset, prefix.data(), prefix.size());
		offset += prefix.size();
		std::memcpy(formatted + offset, name.fileName.data(), name.fileName.size());
		offset += name.fileName.size();
		formatted[offset++] = ':';
		std::memcpy(formatted + offset, lineBuffer, lineBytes);
		offset += lineBytes;
		formatted[offset++] = ':';
		std::memcpy(formatted + offset, columnBuffer, columnBytes);
		return std::string_view(formatted, totalBytes);
	}

	std::string_view UiManager::globalFlowDebugName(GlobalFlowID id) {
		constexpr std::string_view prefix = "@global/";
		const size_t totalBytes = prefix.size() + id.debugName.size();
		char* formatted = allocBytes(totalBytes, alignof(char));
		std::memcpy(formatted, prefix.data(), prefix.size());
		std::memcpy(formatted + prefix.size(), id.debugName.data(), id.debugName.size());
		return std::string_view(formatted, totalBytes);
	}
#endif

	FlowElementID UiManager::resolveLocalElementID(
		FlowElementID parent,
		FlowDefinitionID definition,
		LocalElementName name) {
		if (!parent || !definition || !name) {
			throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		}
		return detail::element_id::resolveLocal(
			parent,
			definition,
			name.token
#if FLOWUI_CONFIG_DEV_MODE
			, joinFlowDebugPath(parent.debugName, name.debugName)
#endif
		);
	}

	FlowElementID UiManager::resolveLocalElementID(
		FlowElementID parent,
		FlowDefinitionID definition,
		RuntimeElementName name) {
		if (!parent || !definition || !name) {
			throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		}
		return detail::element_id::resolveLocal(
			parent,
			definition,
			name.token
#if FLOWUI_CONFIG_DEV_MODE
			, joinFlowDebugPath(parent.debugName, name.debugName)
#endif
		);
	}

	FlowElementID UiManager::resolveIndexedElementID(
		FlowElementID parent,
		FlowDefinitionID definition,
		IndexedElementName name) {
		if (!parent || !definition || !name) {
			throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		}
		return detail::element_id::resolveLocal(
			parent,
			definition,
			name.token
#if FLOWUI_CONFIG_DEV_MODE
			, joinFlowDebugPath(parent.debugName, indexedFlowDebugName(name))
#endif
		);
	}

	FlowElementID UiManager::resolveAutomaticElementID(
		FlowElementID parent,
		FlowDefinitionID definition,
		AutoElementName name) {
		if (!parent || !definition || !name) {
			throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		}
		return detail::element_id::resolveAutomatic(
			parent,
			definition,
			name.token
#if FLOWUI_CONFIG_DEV_MODE
			, joinFlowDebugPath(parent.debugName, automaticFlowDebugName(name))
#endif
		);
	}

	FlowElementID UiManager::normalizeGlobalElementID(GlobalFlowID id) {
		if (!id) throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		return FlowElementID{
			.value = id.value,
#if FLOWUI_CONFIG_DEV_MODE
			.debugName = globalFlowDebugName(id),
#endif
		};
	}

	FlowElementID UiManager::normalizePartElementID(FlowElementPartID id) const noexcept {
		return FlowElementID{
			.value = id.value,
#if FLOWUI_CONFIG_DEV_MODE
			.debugName = id.debugName,
#endif
		};
	}

	FlowElementPartID UiManager::resolveElementPartID(
		FlowDefinitionID ownerDefinition,
		FlowElementID owner,
		FlowElementPart part) {
		if (!ownerDefinition || !owner || !part) {
			throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
		}
		return FlowElementPartID{
			.value = detail::identity_hash::compose(
				detail::element_id::kPartInstanceDomain,
				ownerDefinition.value,
				owner.value,
				part.token),
#if FLOWUI_CONFIG_DEV_MODE
			.debugName = joinFlowDebugPath(owner.debugName, part.debugName),
#endif
		};
	}

	size_t UiManager::pushFlowScope(FlowElementID id) {
		if (!state_ || !state_->activeFrame || !id) {
			throw FlowUiException(makeError(
				!id ? ErrorCode::InvalidElementId : ErrorCode::FramePhaseViolation,
				ErrorSite::UiManagerOpenElement));
		}
		return state_->flowScopes.push(id);
	}

	void UiManager::restoreFlowScope(size_t depth) noexcept {
		if (state_) state_->flowScopes.restore(depth);
	}

	size_t UiManager::constructedElementDepth() const noexcept {
		return state_ ? state_->constructedElementStack.size() : 0;
	}

	void UiManager::closeConstructedToDepth(
		size_t depth, bool warn, bool autoClosedAtFrameEnd) noexcept {
		if (!state_ || depth >= state_->constructedElementStack.size()) return;
		const size_t closedCount = state_->constructedElementStack.size() - depth;
		while (state_->constructedElementStack.size() > depth) {
			manager_storage::ConstructedElementFrame frame =
				std::move(state_->constructedElementStack.back());
			Clay__CloseElement();
			FLOWUI_MEMORY_DEMAND_RECORD(state_->capacity_demand,
										FlowUi::detail::InitialCapacityTarget::ui_constructed_depth,
										state_->constructedElementStack.size());
			state_->constructedElementStack.pop_back();
			restoreFlowScope(frame.priorFlowScopeDepth);
#if FLOWUI_CONFIG_DEV_MODE
			if (frame.isDevInternal) {
				leaveDevInternalScope();
			}
			state_->devTreeCapture.endFlow(frame.treeToken, warn || autoClosedAtFrameEnd);
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
			frame.subtreeTiming.end();
#endif
		}
#if FLOWUI_CONFIG_DEV_MODE
		if (warn) {
			static constexpr auto source =
				devSystems::makeDevErrorSource("flowui.ui.auto_closed_elements");
			devSystems::recordGlobalDevDiagnostic(
				makeError(
					ErrorCode::FramePhaseViolation,
					ErrorSite::UiManagerCloseElement,
					0u,
					closedCount),
				source);
		}
#else
		(void)warn;
		(void)closedCount;
#endif
	}

	void UiManager::retainConstructedElement(
		Clay_ElementId clayId,
		FlowElementID flowId,
		size_t priorFlowScopeDepth
#if FLOWUI_CONFIG_DEV_MODE
		, devSystems::tooling::DevTreeCapture::Token treeToken
		, bool isDevInternal
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
		, FlowDefinitionID definitionId
#endif
		) {
		manager_storage::ConstructedElementFrame frame{
			.clayId = clayId,
			.flowId = flowId,
			.priorFlowScopeDepth = priorFlowScopeDepth,
#if FLOWUI_CONFIG_DEV_MODE
			.treeToken = treeToken,
			.isDevInternal = isDevInternal,
#endif
		};
#if FLOWUI_CONFIG_DEV_MODE
		if (isDevInternal) {
			enterDevInternalScope();
		}
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
		if (devTimingRecorder_) {
			frame.subtreeTiming.begin(
				*devTimingRecorder_, devSystems::timing_zones::kElementConstructedSubtree,
				devSystems::TimingEntityRef::element(definitionId, flowId));
		}
#endif
		state_->constructedElementStack.push_back(std::move(frame));
	}

	void UiManager::suspendInteraction() noexcept {
		if (!state_)
			return;
		state_->pointer.reset();
		state_->currentInteractionSnapshot = {};
		state_->previousInteractionSnapshot = {};
		state_->frameInputForCurrentLayout = {};
		state_->previousFrameInputForCurrentLayout = {};
		inputFieldManager_.suspendInteraction();
		popupManager_.suspendInteraction();
	}

	void UiManager::advanceFrameInteractionSnapshots() {
		std::swap(state_->previousInteractionSnapshot, state_->currentInteractionSnapshot);
		FLOWUI_MEMORY_DEMAND_RECORD(state_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::ui_hovered_element_ids,
									state_->currentInteractionSnapshot.hoveredElementIds.size());
		state_->currentInteractionSnapshot.hoveredElementIds.clear();
		FLOWUI_MEMORY_DEMAND_RECORD(state_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::ui_pressed_element_ids,
									state_->currentInteractionSnapshot.pressedElementIds.size());
		state_->currentInteractionSnapshot.pressedElementIds.clear();
		FLOWUI_MEMORY_DEMAND_RECORD(state_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::ui_held_element_ids,
									state_->currentInteractionSnapshot.heldElementIds.size());
		state_->currentInteractionSnapshot.heldElementIds.clear();
		FLOWUI_MEMORY_DEMAND_RECORD(state_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::ui_released_element_ids,
									state_->currentInteractionSnapshot.releasedElementIds.size());
		state_->currentInteractionSnapshot.releasedElementIds.clear();
		state_->currentInteractionSnapshot.primaryPositions.clear();
	}

	void UiManager::cancelFrameState() noexcept {
		if (!state_) return;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
		for (auto& frame : state_->constructedElementStack) {
			frame.subtreeTiming.end(devSystems::TimingRecordFlag::Canceled);
		}
#endif
		FLOWUI_MEMORY_DEMAND_RECORD(state_->capacity_demand,
									FlowUi::detail::InitialCapacityTarget::ui_constructed_depth,
									state_->constructedElementStack.size());
		state_->constructedElementStack.clear();
		state_->flowScopes.cancelFrame();
		state_->pointer.reset();
		state_->currentInteractionSnapshot = {};
		popupManager_.cancelFrame();
		state_->frameArena = {};
		state_->activeFrame = {};
#if FLOWUI_CONFIG_DEV_MODE
		devInternalScopeDepth_ = 0;
		state_->devTreeCapture.cancelFrame();
		if (devOverrideEngine_) devOverrideEngine_->cancelWindowFrame(window_);
		state_->flowRootIdTracker.discardFrame();
		state_->clayBridgeIdTracker.discardFrame();
#endif
	}

	const ThemeManager& UiManager::appThemes() const {
		if (!themeManager_) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::UiManagerAccessTheme));
		}
		return *themeManager_;
	}

	Result<std::reference_wrapper<const FlowUiTheme>> UiManager::flowTheme() const noexcept try {
		return theme<FlowUiTheme>();
	} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::UiManagerRender));
}

} // namespace FlowUi
