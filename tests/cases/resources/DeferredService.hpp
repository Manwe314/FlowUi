#pragma once

#include "FlowUi/Private/Contracts/application/RuntimeNotifier.hpp"
#include "FlowUi/Private/Providers/resources/native/NativeResourceService.hpp"

namespace FlowUi::test {

/** Owner-driven mount fixture. A publisher retains only a generation-qualified wake hint. */
struct PreparationTrace {
	detail::RuntimeNotifier publisher;
	unsigned starts = 0;
	unsigned polls = 0;
	unsigned disconnects = 0;
	unsigned pendingTurns = 0;
	bool fail = false;
};
inline thread_local PreparationTrace preparation;

class DeferredService {
	detail::NativeResourceService native_;
	bool started_ = false;

public:
	static constexpr std::uint32_t contractRevision = 1;
	static constexpr bool mayDeferPreparation = true;

	[[nodiscard]] static Result<ResourceConfig>
	frameworkConfig(const ResourceConfig& config) noexcept {
		return detail::NativeResourceService::frameworkConfig(config);
	}

	void installNotifier(detail::RuntimeNotifier notifier) noexcept {
		preparation.publisher = notifier;
	}

	[[nodiscard]] detail::StepResult<true> prepare(const ResourceConfig& config,
												   detail::ResourceLayout& result) noexcept {
		if (!started_) {
			started_ = true;
			++preparation.starts;
		}
		++preparation.polls;
		if (preparation.pendingTurns) {
			--preparation.pendingTurns;
			return detail::RuntimeStep::Pending;
		}
		if (preparation.fail)
			return unexpectedError(
				makeError(ErrorCode::AssetOpenFailed, ErrorSite::ResourceLocate, 42));
		const auto prepared = native_.prepare(config, result);
		if (!prepared)
			return unexpectedError(prepared.error());
		return detail::RuntimeStep::Ready;
	}

	void shutdown() noexcept {
		++preparation.disconnects;
		preparation.publisher = {};
		native_.shutdown();
	}
};

} // namespace FlowUi::test
