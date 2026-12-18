#pragma once
#include "devSystems/devInterface/Memory/Analysis/DevMemoryPlanner.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FSEL/ComboBox.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/MemoryCapacityManifest.hpp"
namespace FlowUi::devSystems::interface_elements {
/* Immutable window-owned dataset, bounded independently of reporting's live ring. */
struct MemoryDataset {
	MemoryLiveRead live{};
	std::vector<MemorySampleSegment> segments{};
	std::string name{};
	uint64_t identity = 0, begin_ns = 0, end_ns = 0;
	uint32_t sample_every_ticks = 1;
	bool snapshot = false, complete = false;
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	bool agentic_capture = false;
#endif
};
/* One staged public configuration target and the evidence used to reevaluate a shared factor. */
struct MemorySettingDraft {
	FlowUi::detail::MemoryCapacityEvidence export_evidence{};
	std::string selection_policy{"manual"};
	double percentile = 100;
	uint64_t headroom = 0;
	bool synthetic = false;
	std::vector<MemoryDemandObservation> evidence{};
	MemoryTuningTargetDescriptor target{};
	MemoryPlan plan{};
	std::string provenance{};
	uint64_t maximum_growths = 0, final_budget = 0;
	MemoryPlannerSettings recipe{};
	uint64_t origin_scope = 0, origin_target = 0, evidence_revision = 0;
	bool maximum_only = false;
	bool complete = false;
};
/* Scope recipe; evidence selection travels with the policy, independently of plot navigation. */
struct MemoryCapacityRecipe {
	MemoryPlannerSettings planner = [] {
		MemoryPlannerSettings settings;
		settings.margin_percent = 5;
		settings.weighting = 1;
		return settings;
	}();
	uint64_t evidence_mode = 1, dataset = 0, begin_ns = 0, end_ns = 0;
	[[nodiscard]] bool operator==(const MemoryCapacityRecipe&) const noexcept = default;
};
/* Explicit scope/target specialization and the exact target set covered by a lock. */
struct MemoryCapacityRule {
	std::vector<MemoryCapacityTargetId> locked_targets{};
	MemoryCapacityRecipe recipe{};
	uint64_t scope = 0, target = 0;
	bool locked = false;
};
/* Bounded undo snapshot; running allocations are never changed by authoring. */
struct MemoryCapacityUndo {
	std::vector<MemoryCapacityRule> pending_editors{};
	std::vector<MemoryCapacityRule> rules{};
	std::vector<MemorySettingDraft> staged{};
	double shared_factor = 1.5;
};
/* One canonical target's preview, including excluded/locked descendants. */
struct MemoryCapacityProposal {
	MemorySettingDraft draft{};
	std::string label{}, message{};
	uint64_t current = 0;
	bool available = false, protected_rule = false, locked = false, exceeded = false;
};
/* Shared authoring model for the five-stage capacity tool and its scope ledger. */
struct MemoryCapacityToolState {
	std::vector<MemoryCapacityRule> pending_editors{};
	std::vector<MemoryCapacityRule> rules{};
	std::vector<MemoryCapacityUndo> undo{};
	std::vector<MemoryCapacityProposal> proposals{};
	std::vector<FSEL::ComboBoxOption> target_options{}, rule_options{};
	std::vector<std::string> rule_labels{};
	MemoryCapacityRecipe editor{}, evaluated_editor{}, loaded_editor{};
	std::string message{};
	uint64_t scope = UINT64_MAX, editor_target = 0, selected_target = 0, selected_rule = 0;
	uint64_t strategy = 0, previous_strategy = 0, last_preview_ns = 0;
	uint64_t exceeded_locks = 0;
	bool runtime_growth = true;
	bool advanced = false, show_targets = false, show_ledger = true, show_diagnostics = false;
};
/* Surface-owned dataset, planner and settings-review state. No production configuration writes. */
struct MemoryAnalysisState {
	MemoryCapacityToolState capacity_tool{};
	std::vector<MemoryDataset> datasets{};
	std::vector<FSEL::ComboBoxOption> dataset_options{};
	std::vector<MemorySettingDraft> staged{};
	std::vector<MemoryDemandObservation> evidence{};
	std::vector<FSEL::ComboBoxOption> target_options{};
	std::vector<MemoryTuningTargetDescriptor> targets{};
	std::optional<MemoryPlan> plan{};
	std::array<std::optional<MemoryPlan>, 3> candidates{};
	MemoryPlannerSettings planner{}, evaluated_settings{};
	std::string message{}, planner_message{}, capture_name{"Memory workload"};
	uint64_t dataset = 0, previous_dataset = 0, next_dataset = 1;
	uint64_t recording = 0, recording_begin_ns = 0, last_refresh_ns = 0, evidence_revision = 0;
	uint64_t target = 0, evaluated_target = 0, evidence_mode = 0, previous_preset = UINT64_MAX;
	uint64_t ui_action = 0, evaluated_subject = UINT64_MAX, evaluated_dataset = UINT64_MAX,
			 evaluated_evidence_mode = UINT64_MAX;
	uint64_t pending_action = 0, staged_revision = 0, baseline_dataset = 0;
	double recording_seconds = 0, shared_factor = 1.5;
	bool show_recording_settings = false, show_quality = false, show_planner = true,
		 show_review = false;
	uint32_t sample_every_ticks = 1;
	bool include_recent = true, record_shortcut = false;
	bool replace_pending = false, shared_factor_pending = false;
};
/* Convert staged selections to a validated payload. Staging/export never changes live allocations.
 */
[[nodiscard]] Result<FlowUi::detail::MemoryCapacityManifest>
export_staged_memory_capacities(const MemoryAnalysisState& state,
								bool acknowledge_incomplete = false) noexcept;
/* Find the selected immutable dataset; null selects live reporting. */
[[nodiscard]] const MemoryDataset*
selected_memory_dataset(const MemoryAnalysisState& state) noexcept;
/* Update recording/dataset transitions and rebuild stable combobox options. */
void update_memory_session(MemoryAnalysisState& state, DevMemoryReporting& reporting);
/* Preserve recent history or one coherent instant reading; records are explicitly bounded. */
[[nodiscard]] Status save_memory_dataset(MemoryAnalysisState& state, DevMemoryReporting& reporting,
										 bool snapshot, uint64_t begin_ns = 0, uint64_t end_ns = 0);
/* Remove selected saved data, preserving live collection and staged settings. */
void delete_memory_dataset(MemoryAnalysisState& state);
/* Confirm one common factor and reevaluate every staged target before changing it. */
[[nodiscard]] Status stage_memory_setting(MemoryAnalysisState& state,
										  const MemoryTuningTargetDescriptor& target,
										  bool confirm_replace = false,
										  bool confirm_factor = false);
} // namespace FlowUi::devSystems::interface_elements
#endif
