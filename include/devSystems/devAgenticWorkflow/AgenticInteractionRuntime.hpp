#pragma once

/** @file
 * @brief Public AgenticInteractionRuntime declarations for optional development services.
 */
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#if FLOW_UI_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticCommands.hpp"
#include "devSystems/devAgenticWorkflow/AgenticInteraction.hpp"
#include "devSystems/devAgenticWorkflow/AgenticSnapshot.hpp"
#include "FlowUi/Public/Core/managers/types/InputTypes.hpp"
#include <memory>

namespace FlowUi {
class App;
}
namespace FlowUi::devSystems::agentic {
class AgenticWorkflowService;
class AgenticInteractionTargetRegistry;
class AgenticActionRegistry;
/** Platform-thread executor owned by the App service; workers receive only sealed evidence. */
class AgenticInteractionRuntime {
public:
	/**
	 * @brief Bind platform-thread execution to borrowed service/application dependencies and
	 * copied control policy.
	 */
	AgenticInteractionRuntime(AgenticWorkflowService& service, App& application,
							  const AgenticWorkflowConfig& configuration);
	/**
	 * @brief Release owned execution state; borrowed application dependencies must still be
	 * alive.
	 */
	~AgenticInteractionRuntime();
	AgenticInteractionRuntime(const AgenticInteractionRuntime&) = delete;
	AgenticInteractionRuntime& operator=(const AgenticInteractionRuntime&) = delete;
	/** Dispatch a validated live interaction/action operation on the platform thread. */
	[[nodiscard]] Result<Json> command(const AgenticCommandRequest& request) noexcept;
	/** C++ scenario entry; an owner job permits composition without taking a second capture lease.
	 */
	[[nodiscard]] Result<AgenticJobId> start_plan(const Json& plan,
												  std::string_view idempotency_key = {},
												  std::string_view owner_job_id = {}) noexcept;
	/** Owned execution result for nonblocking application/scenario completion checks. */
	[[nodiscard]] Result<AgenticInteractionResult>
	query_result(std::string_view job_id) const noexcept;
	/** Replace assessed input only for an executor-owned window, otherwise apply physical handoff.
	 */
	[[nodiscard]] Status select_input(const EvidenceFrameKey& key, FrameInput& input,
									  float ui_scale) noexcept;
	/** Copy the completed layout's interaction/focus observations before its storage is reused. */
	void observe_ui(const EvidenceFrameKey& key) noexcept;
	/** Preserve cancellation/presentation outcome independently of input delivery. */
	void observe_frame(const AgenticFrameRecord& frame) noexcept;
	/** Advance acknowledged work without manufacturing application frames. */
	void advance(std::uint64_t app_tick, std::uint64_t now_ns) noexcept;
	/** Attach immutable bounded interaction artifacts to their owning capture before publication.
	 */
	[[nodiscard]] Status materialize(AgenticCaptureSnapshot& snapshot) noexcept;
	/** A capture cutoff stops new input and waits only for bounded release observations. */
	[[nodiscard]] bool ready_to_materialize(std::string_view capture_job_id) noexcept;
	/** Stop execution and record unavailable release observations when no further frame can run. */
	void shutdown() noexcept;
	/** Carry the non-owning App dependency across movement of the public App wrapper. */
	void rebind_application(App& application) noexcept;
	/**
	 * @brief Return whether this runtime has admitted execution work that remains active.
	 */
	[[nodiscard]] bool active() const noexcept;
	/** @brief Return whether the execution lease currently controls input for window_id. */
	[[nodiscard]] bool controls_window(std::uint64_t window_id) const noexcept;
	/** @brief Return whether execution ownership currently permits capture admission. */
	[[nodiscard]] bool admits_capture() const noexcept;
	/** @brief Return whether job_id names execution owned by this runtime. */
	[[nodiscard]] bool owns_job(std::string_view job_id) const noexcept;
	/**
	 * @brief Return estimated currently owned runtime storage in bytes, excluding borrowed
	 * application resources.
	 */
	[[nodiscard]] std::uint64_t owned_memory_bytes() const noexcept;
	/** @brief Borrow the platform-thread target registry; the runtime owns its lifetime. */
	[[nodiscard]] AgenticInteractionTargetRegistry& targets() noexcept;
	/**
	 * @brief Borrow the platform-thread action export registry; the runtime owns its lifetime.
	 */
	[[nodiscard]] AgenticActionRegistry& actions() noexcept;

private:
	friend class AgenticWorkflowService;
	/* Owner-synchronized metadata/cancellation never enters application callbacks or JSON
	 * encoding. */
	[[nodiscard]] std::string_view capture_job_id(std::string_view job_id) const noexcept;
	[[nodiscard]] Status request_cancel(std::string_view job_id) noexcept;
	struct Impl;
	std::unique_ptr<Impl> impl_;
};
} // namespace FlowUi::devSystems::agentic
#endif
