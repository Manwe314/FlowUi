#pragma once

#include <cstdint>
#include <exception>
#include <type_traits>
#include <variant>

#include "FlowUi/Public/Core/errorManagement/Result.hpp"

namespace FlowUi {
namespace detail {
struct RunSessionAccess;
}

/**
 * Copyable control for one accepted callback run. Dropping every copy leaves the run alive.
 * Keep the host and its module available until all handles and queued callbacks are disconnected.
 */
class RunSession final {
public:
	/**
	 * Request orderly stop by the next owner turn. Repeated active requests succeed.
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

/** The launch failed before startup. The failed attempt holds no admission. */
struct RunRejected {
	/** Preserve the original failure. A missing cause is a contract violation. */
	explicit RunRejected(FlowUiError cause) noexcept
		: error(cause ? cause
					  : makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppConstruct)) {}
	FlowUiError error;
};

/** The blocking driver has destroyed the runtime. Startup failures also arrive here. */
struct RunCompleted {
	Status terminalStatus;
};

/** The host owns the cold run and will deliver the first turn after return. */
struct RunAccepted {
	RunSession session;
};

/**
 * Immutable launch outcome. Acceptance provides no readiness or retirement observation.
 * An embedding must keep borrowed state alive until its own terminal notification after
 * release, or for the host lifetime when no notification exists. An error observer can
 * receive individual occurrences throughout a run and cannot certify retirement.
 */
using RunResult = std::variant<RunRejected, RunCompleted, RunAccepted>;
static_assert(std::is_nothrow_move_constructible_v<RunResult>);

} // namespace FlowUi
