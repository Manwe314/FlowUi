#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <array>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "devSystems/devTooling/bake/DevBakeTypes.hpp"

namespace FlowUi::devSystems::tooling {

/** @brief Independent persisted destination domain in a Changes review. */
enum class DevChangesDomain : std::uint8_t {
	/** @brief Element parameter assignments. */
	Elements,
	/** @brief Named theme assignments. */
	Themes,
	/** @brief Memory capacities and shared growth policy. */
	Memory
};
/** @brief Effect of a review decision on the exact candidate manifest. */
enum class DevChangesOperation : std::uint8_t {
	/** @brief Retain the saved destination. */
	Keep,
	/** @brief Create a destination absent on disk. */
	Add,
	/** @brief Replace the saved destination value. */
	Update,
	/** @brief Delete the saved destination. */
	Remove,
	/** @brief Produce no persisted difference. */
	NoChange
};
/** @brief Resolution and conflict state independent of review decisions. */
enum class DevChangesValidity : std::uint8_t {
	/** @brief Destination is resolved and valid. */
	Ready,
	/** @brief Required observation or source is unavailable. */
	Unavailable,
	/** @brief Destination cannot be resolved against current metadata. */
	Unresolved,
	/** @brief Disk and proposed edits require an explicit review decision. */
	Conflict,
	/** @brief Candidate value or metadata failed validation. */
	Invalid
};
/** @brief User-selected treatment of one persisted destination. */
enum class DevChangesDecision : std::uint8_t {
	/** @brief Use the current live/staged proposal. */
	IncludeProposal,
	/** @brief Exclude the proposal from this review candidate. */
	OmitProposal,
	/** @brief Keep the current on-disk assignment. */
	RetainDisk,
	/** @brief Remove the destination from the next manifest. */
	Remove
};

/**
 * @brief A manifest decision survives sorting, filtering and schema refresh through its owned key.
 */
struct DevChangesDecisionEntry {
	/** @brief Owned canonical destination key, independent of row position. */
	std::string key{};
	/** @brief User-selected treatment of this destination in the next manifest. */
	DevChangesDecision decision = DevChangesDecision::IncludeProposal;
	/** Disk head explicitly reviewed when confirming a proposal or removal after a conflict. */
	std::string disk_revision{};
};

/**
 * @brief Owned adapter snapshot.
 *
 * Missing optional controls retain disk values unless explicitly cleared.
 */
struct DevChangesReviewRequest {
	/** @brief Owned per-destination decisions to apply when building the candidate. */
	std::vector<DevChangesDecisionEntry> decisions{};
	/** @brief Optional staged capacity selection payload. */
	std::optional<FlowUi::detail::MemoryCapacityManifest> prepared_memory{};
	/** Earlier owned disk baseline used to expose external same-destination edits on refresh. */
	std::optional<DevBakeManifest> opened_manifest{};
	/** @brief Revision of the staged memory selection that this request reviewed. */
	std::uint64_t memory_revision = 0;
	/** @brief Explicitly remove all persisted memory settings. */
	bool clear_memory_section = false;
	/** @brief Explicitly remove the saved growth-factor control. */
	bool clear_growth_factor = false;
	/** @brief Explicitly remove the saved runtime-growth control. */
	bool clear_runtime_growth = false;
};

/**
 * @brief One persisted destination, with independent operation, validity and decision dimensions.
 */
struct DevChangesReviewRow {
	std::optional<DevBakeEntry> disk_entry{}, /**< Saved assignment, if present. */
		proposed_entry{}; /**< Proposed assignment, if present. */
	std::optional<FlowUi::detail::MemoryCapacitySelection> disk_memory{}, /**< Saved capacity, if present. */
		proposed_memory{}; /**< Staged capacity, if present. */
	std::string key{}, /**< Canonical owned destination identity. */
		target_name{}, /**< Owned target display label. */
		field_path{}, /**< Owned nested field or capacity path. */
		on_disk{}, /**< Formatted current disk value. */
		proposal{}, /**< Formatted live or staged proposal. */
		next_value{}; /**< Formatted value produced by the current decision. */
	std::string reason{}, /**< Explanation of a validation issue or conflict. */
		origin{}, /**< Source of this proposed change. */
		authored_value{}, /**< Formatted application-authored baseline. */
		compiled_value{}, /**< Formatted value embedded in the executable. */
		live_value{}; /**< Formatted current effective value. */
	/** @brief Element, theme, or memory destination domain. */
	DevChangesDomain domain = DevChangesDomain::Elements;
	/** @brief Change that the current decision produces in the candidate. */
	DevChangesOperation operation = DevChangesOperation::Keep;
	/** @brief Independent resolution/conflict/validation state. */
	DevChangesValidity validity = DevChangesValidity::Ready;
	/** @brief Decision currently applied to this destination. */
	DevChangesDecision decision = DevChangesDecision::IncludeProposal;
	/** @brief Whether the destination exists in the on-disk manifest. */
	bool has_disk = false;
	/** @brief Whether a live or staged proposal exists. */
	bool has_proposal = false;
	/** @brief Whether the proposal requests removal of the destination. */
	bool proposal_removes = false;
	/** @brief Whether this row prevents committing the current candidate. */
	bool blocking = false;
};

/** @brief Counts derive from the exact candidate output, independent of visible UI filters. */
struct DevChangesReviewCounts {
	/** @brief Candidate row counts indexed by DevChangesDomain. */
	std::array<std::size_t, 3> domains{};
	std::size_t additions = 0, /**< Number of new persisted destinations. */
		updates = 0, /**< Number of changed persisted destinations. */
		removals = 0, /**< Number of removed persisted destinations. */
		retained = 0; /**< Number of destinations retained from disk. */
	std::size_t omitted = 0, /**< Number of proposals omitted by review decisions. */
		conflicts = 0, /**< Number of conflicting destinations. */
		errors = 0, /**< Number of validation errors. */
		warnings = 0; /**< Number of nonblocking warnings. */
	std::size_t live_edits = 0, /**< Number of considered live edits. */
		prepared_memory = 0; /**< Number of staged memory selections. */
	/** @brief Number of persisted destinations changed by this plan. */
	[[nodiscard]] std::size_t pending() const noexcept { return additions + updates + removals; }
};

/**
 * @brief Frozen, owned review and exact candidate.
 *
 * Commit revalidates its disk/schema/proposal revisions.
 */
struct DevChangesReviewPlan {
	/** @brief Owned exact next manifest produced by this plan. */
	DevBakeManifest candidate{};
	/** @brief Owned manifest read while computing the plan. */
	DevBakeManifest disk_manifest{};
	/** @brief Owned review decisions and staged selection inputs. */
	DevChangesReviewRequest request{};
	/** @brief Owned rows across every domain, before UI filtering. */
	std::vector<DevChangesReviewRow> rows{};
	/** @brief Native path whose exact revision must still match at commit. */
	std::filesystem::path manifest_path{};
	std::string disk_revision{}, /**< Exact disk-content revision reviewed by this plan. */
		candidate_json{}, /**< Owned exact serialized candidate contents. */
		error{}; /**< Owned plan-level diagnostic when review failed. */
	/** @brief Candidate-wide change, conflict, and diagnostic totals. */
	DevChangesReviewCounts counts{};
	std::uint64_t schema_generation = 0, /**< Schema publication used to prepare this plan. */
		proposal_revision = 0, /**< Live proposal revision reviewed by this plan. */
		memory_revision = 0; /**< Staged memory revision reviewed by this plan. */
	/** @brief Whether the current disk manifest was successfully read and validated. */
	bool valid_disk = false;
	/** @brief Whether all required inputs resolved and no blocking row remains. */
	bool can_commit = false;
	/** @brief Whether candidate changes require regenerating/rebuilding compiled defaults. */
	bool rebuild_required = false;
};

/** @brief Canonical identity includes scope and complete nested path, never a transient row index. */
[[nodiscard]] std::string changes_entry_key(const DevBakeEntry& entry) noexcept;
/** @brief Registered memory capacity identity; shared controls use the reserved policy prefix. */
[[nodiscard]] std::string changes_memory_key(std::string_view key) noexcept;
/** @brief Human-readable operation for shared Changes presentation. */
[[nodiscard]] std::string_view changes_operation_name(DevChangesOperation operation) noexcept;
/** @brief Human-readable validation state for shared Changes presentation. */
[[nodiscard]] std::string_view changes_validity_name(DevChangesValidity validity) noexcept;

} // namespace FlowUi::devSystems::tooling

#endif
