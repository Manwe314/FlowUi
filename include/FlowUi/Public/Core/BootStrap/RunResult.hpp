#pragma once

#include <cstdint>
#include <exception>
#include <type_traits>
#include <variant>

#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

namespace FlowUi {
namespace detail {
struct RunSessionAccess;
}

/** @addtogroup flowui_app
 * @{
 */

/**
 * @brief Copyable control handle for one accepted callback run.
 *
 * Dropping every copy leaves the run alive.
 * Keep the host and its module available until all handles and queued callbacks are disconnected.
 */
class RunSession final {
public:
	/**
	 * @brief Request orderly stop by the next owner turn. Repeated active requests succeed.
	 * Returns WrongThread off the owner thread and AppUnavailable for a retired session.
	 */
	[[nodiscard]] Status requestStop() const noexcept { return requestStop_(generation_); }

private:
	friend struct detail::RunSessionAccess;
	using StopFunction = Status (*)(std::uint64_t) noexcept;

	RunSession(std::uint64_t generation, StopFunction stop) noexcept
		: generation_(generation), requestStop_(stop) {
		if (!generation || !stop)
			std::terminate();
	}

	std::uint64_t generation_;
	StopFunction requestStop_;
};

/** @brief The launch failed before startup. The failed attempt holds no admission. */
struct RunRejected {
	/** @brief Preserve the original failure. A missing cause is a contract violation. */
	explicit RunRejected(FlowUiError cause) noexcept
		: error(cause ? cause
					  : makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppConstruct)) {}
	/** Cause of rejection. The driver owes no callbacks for this attempt. */
	FlowUiError error;
};

/** @brief The blocking driver has destroyed the runtime. Startup failures also arrive here. */
struct RunCompleted {
	/** Final outcome after teardown. On failure inspect terminalStatus.error(). */
	Status terminalStatus;
};

/** @brief The host accepted the run and must deliver its first and subsequent turns.
 * Startup and renderer initialization may still fail. Keep servicing the host through teardown. */
struct RunAccepted {
	/** Non-owning stop control. A successful stop request still requires host turns. */
	RunSession session;
};

/**
 * @brief Distinguish rejection, blocking completion and host acceptance after run().
 *
 * Acceptance provides no readiness or retirement observation.
 * An embedding must keep borrowed state alive until its own terminal notification after
 * release, or for the host lifetime when no notification exists. An error observer can
 * receive individual occurrences throughout a run and cannot certify retirement.
 */
using RunResult = std::variant<RunRejected, RunCompleted, RunAccepted>;
static_assert(std::is_nothrow_move_constructible_v<RunResult>);

/** @} */

} // namespace FlowUi
