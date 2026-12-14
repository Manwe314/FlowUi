#pragma once

#include "FlowUi/Public/Core/application/RunResult.hpp"

namespace FlowUi::detail {

/** Only the selected driver can issue a handle to an installed session. */
struct RunSessionAccess {
	[[nodiscard]] static RunSession create(std::uint64_t generation,
										   RunSession::StopFunction stop) noexcept {
		return RunSession{generation, stop};
	}
};

} // namespace FlowUi::detail
