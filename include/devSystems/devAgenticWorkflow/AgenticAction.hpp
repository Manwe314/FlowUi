#pragma once

/** @file
 * @brief Public AgenticAction declarations for optional development services.
 */
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticTypes.hpp"
#include "FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp"
#include <functional>
#include <vector>
namespace FlowUi {
class AppService;
class ActionManager;
} // namespace FlowUi
namespace FlowUi::devSystems::agentic {
/**
 * @brief Metadata for an explicitly exported action. A catalogue listing alone grants no permission.
 */
struct AgenticActionDeclaration {
	std::string action_id, /**< Application-declared exported action identity. */
		description; /**< Owned description of the exported action. */
	Json argument_schema = Json::make_object(), /**< Owned JSON schema describing accepted exported action arguments. */
		result_schema = Json::make_object(); /**< Owned JSON schema describing exported action results. */
	/** @brief Expected or declared monotonically versioned application export identity. */
	std::uint64_t revision = 1;
	bool mutating = true, /**< Whether this declaration may change application state. */
		asynchronous = false; /**< Whether action dispatch requires a later completion acknowledgement. */
};
/**
 * @brief Owned request identity forwarded unchanged to application adapters and invocation
 * receipts.
 */
struct AgenticActionInvocation {
	std::string action_id, /**< Application-declared exported action identity. */
		plan_id, /**< Caller-supplied owning interaction plan identity. */
		step_id, /**< Application-declared semantic step identity. */
		request_id; /**< Caller retry and response correlation identity. */
	/**
	 * @brief Owned request or semantic action arguments; callback objects are never serialized.
	 */
	Json arguments = Json::make_object();
	std::uint64_t revision = 0, /**< Application export revision expected by the caller. */
		deadline_monotonic_ns = 0, /**< Absolute deadline in monotonic nanoseconds. */
		invocation_sequence = 0, /**< Sequence number assigned by the executor. */
		window_id = 0; /**< Stable application window identity. */
};
/**
 * @brief Track dispatch and application completion separately.
 *
 * Check completed before interpreting completion_succeeded. A timeout or observation failure leaves
 * prior dispatch in effect.
 */
struct AgenticActionReceipt {
	/** @brief Owned action request and sequencing metadata associated with this receipt. */
	AgenticActionInvocation invocation;
	Json result = Json::make_object(), /**< Owned decoded action result representation. */
		completion_token; /**< Owned adapter token used to poll asynchronous completion without redispatching. */
	/**
	 * @brief Explicit machine-readable or diagnostic explanation of an outcome or limitation.
	 */
	std::string reason;
	std::uint64_t dispatched_monotonic_ns = 0, /**< Monotonic application dispatch timestamp, in nanoseconds. */
		completed_monotonic_ns = 0; /**< Monotonic completion time in nanoseconds, or zero if unavailable. */
	bool dispatched = false, /**< The application received the dispatch. */
		completed = false, /**< The application acknowledged completion. */
		completion_succeeded = false; /**< Application completion succeeded, beyond successful dispatch. */
	/**
	 * @brief Whether completion/result observation terminated without reliable evidence.
	 * Timeout, cancellation, callback failure and invalid result evidence do not acknowledge business completion
	 * or roll back prior dispatch. The executor does not redispatch this invocation.
	 */
	bool completionObservationFailed = false;
};
/**
 * @brief Decode an exported action before dispatch and return owned results or a pending token.
 *
 * Callbacks run at a platform-thread safe point. Keep any referenced application state alive for as
 * long as the adapter can be called.
 */
struct AgenticActionAdapter {
	/** @brief Required typed decoder invoked before any application dispatch side effect. */
	std::function<Result<Json>(const Json&)> decode_arguments;
	/** @brief Required application dispatch callback receiving validated typed arguments. */
	std::function<Result<AgenticActionReceipt>(AppService&, const AgenticActionInvocation&, const Json&)>
		invoke;
	/**
	 * @brief Optional completion callback for a previously dispatched asynchronous action.
	 */
	std::function<Result<AgenticActionReceipt>(AppService&, const AgenticActionReceipt&)> poll_completion;
	/**
	 * @brief Optional platform-thread predicate returning current action availability or an
	 * explicit error.
	 */
	std::function<Result<bool>(const AppService&)> available;
	/**
	 * @brief Optional callback requesting application cancellation; prior dispatch is not rolled
	 * back.
	 */
	std::function<Status(AppService&, const AgenticActionReceipt&)> cancel;
};
/**
 * @brief Explicit exports and typed adapters.
 *
 * The runtime owns sequencing, deadlines and exclusivity.
 */
class AgenticActionRegistry {
public:
	/** @brief Construct an empty exported-action registry bounded by maximum_actions. */
	explicit AgenticActionRegistry(std::size_t maximum_actions = 256) noexcept;
	/** @brief Export a bound parameterless application action through ActionManager dispatch. */
	[[nodiscard]] Status register_bound_action(AgenticActionDeclaration declaration,
											   AppActionCall call) noexcept;
	/** @brief Export an explicit application decoder and result/completion adapter. */
	[[nodiscard]] Status register_action(AgenticActionDeclaration declaration,
										 AgenticActionAdapter adapter) noexcept;
	/** @brief Remove an export only when its declared revision still matches. */
	[[nodiscard]] Status unregister_action(std::string_view action_id,
										   std::uint64_t revision) noexcept;
	/** @brief Discover exports with current binding/availability and declared completion contract. */
	[[nodiscard]] Result<Json> list(AppService& application, std::size_t limit = 100,
									std::size_t cursor = 0) const noexcept;
	/** @brief Validate expected revision and decode all arguments before any dispatch side effect. */
	[[nodiscard]] Result<AgenticActionReceipt>
	invoke(AppService& application, const AgenticActionInvocation& invocation) noexcept;
	/** @brief Poll application acknowledgement without redispatching a pending action. Observation
	 * failure retains dispatch/completion facts and terminates further polling of this receipt. */
	[[nodiscard]] Result<AgenticActionReceipt> poll(AppService& application,
													const AgenticActionReceipt& receipt) noexcept;
	/** @brief Invoke a declared cancellation adapter; dispatched work cannot be rolled back implicitly. */
	[[nodiscard]] Status cancel(AppService& application, const AgenticActionReceipt& receipt) noexcept;
	/** @brief Owned result representation suitable for copied action evidence. */
	[[nodiscard]] static Json describe(const AgenticActionReceipt& receipt);

private:
	struct Entry {
		AgenticActionDeclaration declaration;
		AgenticActionAdapter adapter;
		AppActionCall bound{};
	};
	[[nodiscard]] const Entry* find(std::string_view action_id) const noexcept;
	[[nodiscard]] Status insert(Entry entry) noexcept;
	std::vector<Entry> entries_;
	std::size_t maximum_actions_;
};
} // namespace FlowUi::devSystems::agentic
#endif
