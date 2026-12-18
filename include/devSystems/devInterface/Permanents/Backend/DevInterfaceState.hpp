#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "FlowUi/Public/Core/Service/windows/DevSnapshotTypes.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "devSystems/devInterface/Diagnostics/DevDiagnosticsModel.hpp"
#include "devSystems/devInterface/Changes/DevChangesModel.hpp"
#include "devSystems/devInterface/Catalogue/DevCatalogueModel.hpp"
#include "devSystems/devInterface/Inspect/DevThemeEditorModel.hpp"
#include "devSystems/devInterface/Memory/Selector/DevMemorySelection.hpp"
#include "devSystems/devInterface/Memory/Workbench/DevMemoryWorkbenchData.hpp"
#include "devSystems/devInterface/Performance/Workbench/DevTimelineData.hpp"
#include "devSystems/devTooling/override/DevOverrideTypes.hpp"

namespace FlowUi::devSystems {

enum class DevInterfaceTab : uint8_t {
	Inspect,
	Performance,
	Memory,
	Diagnostics,
	Changes,
	Catalogue,
};

enum class DevApplicationState : uint8_t {
	Running,
	Paused,
	FrameStepping,
};

struct DevInterfaceEditorClipboard {
	tooling::DevTypeId type = 0u;
	std::string typeName{};
	tooling::DevOwnedValue value{};

	[[nodiscard]] explicit operator bool() const noexcept {
		return type != 0u && static_cast<bool>(value);
	}
};

struct DevInterfaceEditTransaction {
	std::string description{};
	std::vector<tooling::DevOverrideCommand> forward{};
	std::vector<tooling::DevOverrideCommand> inverse{};
	DevInterfaceEditorClipboard clipboardBefore{};
	DevInterfaceEditorClipboard clipboardAfter{};
	bool changesClipboard = false;
};

/* Persistent orchestration state owned by the singleton interface element. */
struct DevInterfaceState {
	uint64_t capture_start_mode = 0, capture_end_mode = 2, capture_budget_window = 0;
	uint64_t capture_key = 297, capture_modifiers = 3;
	float capture_duration_seconds = 5, capture_budget_ms = 16.6f, capture_tail_seconds = .5f;
	std::string capture_error{};
	std::string performance_export_path{};
	std::vector<DevWindowInfo> capture_windows{}, pending_capture_windows{};
	uint64_t capture_metadata_generation = 0;
	uint64_t performance_export_generation = 0;
	DevPerformanceSelection performance_selection{};
	DevDiagnosticsState diagnostics{};
	DevChangesState changes{};
	DevCatalogueState catalogue{};
	DevMemorySelection memory_selection{};
	interface_elements::DevMemoryWorkbenchState memory_workbench{};
	interface_elements::DevTimelineState performance_timeline{};
	DevInterfaceEditorClipboard editorClipboard{};
	interface_elements::theme_editor::ThemeEditorModel theme_editor_model{};
	std::string searchQuery{};
	std::string lastActionMessage = "Developer interface initialized";
	FlowElementID selectedElementId{};
	std::vector<DevInterfaceEditTransaction> editUndoStack{};
	std::vector<DevInterfaceEditTransaction> editRedoStack{};
	// RadioChoice binds to an unsigned selection value. This is normalized to a
	// valid DevInterfaceTab by DevContentHeader on every build.
	uint64_t activeTab = static_cast<uint64_t>(DevInterfaceTab::Inspect);
	WindowId selectedWindowId = MainWindowId;
	WindowId validated_window_id = InvalidWindowId;
	WindowId interface_window_id = InvalidWindowId;
	// Inspect selector controls use unsigned values to bind directly to FSEL.
	// Forest: 0 = Flow, 1 = Clay. Definition 0 means no filter.
	uint64_t inspectForest = 0u;
	tooling::DevTypeId inspect_theme_type = 0;
	ResourceKey inspect_theme_variant{};
	uint64_t inspect_theme_key = 0;
	uint64_t inspect_theme_filter = 0;
	uint64_t inspect_theme_tab = 0;
	tooling::DevFieldId inspect_theme_group = 0;
	bool inspect_theme_all_variants = false;
	uint64_t inspectDefinitionFilter = 0u;
	// Selection is intentionally independent from the active tab. A key of zero
	// means that no tree node is selected; kind is 1 for Flow and 2 for Clay.
	uint64_t inspectSelectedNodeKind = 0u;
	uint64_t inspectSelectedNodeKey = 0u;
	// Inspector detail tabs: 0 = Parameters, 1 = State, 2 = Resources,
	// 3 = Changes.
	uint64_t inspectInspectorTab = 0u;
	uint64_t nextEditTransaction = 1u;

	std::size_t interfaceMemoryBytes = 0;
	uint64_t cpuReportingLevel = FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1 ? 1u : 0u;

	DevApplicationState applicationState = DevApplicationState::Running;

	uint32_t unbakedChangeCount = 0u;
	uint32_t activeErrorCount = 0;

	float selectorWidth = 280.0f;
	float inspectorWidth = 320.0f;
	uint64_t inspect_selection_revision = 0u;
	uint8_t inspect_reveal_frames = 0u;
	bool panelPinned = false;
};

} // namespace FlowUi::devSystems

#endif
