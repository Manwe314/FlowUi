#pragma once

#include <chrono>
#include <optional>
#include <variant>

#include "FlowUi/Public/Core/errorManagement/Result.hpp"

namespace FlowUi::detail {

/** Permission to perform maintenance alone, or also sweep eligible windows once. */
enum class FrameOpportunity { None, Available };
enum class RuntimeStep { Pending, Ready };
enum class WindowFrameOutcome { Skipped, Deferred, Submitted };

/** Earliest maintenance deadline and whether a visible pass can usefully proceed. */
struct RuntimeWake {
	std::optional<std::chrono::steady_clock::time_point> maintenanceAt;
	bool wantsVisualTurn = false;
};

/** A wake plan, or terminal status certifying that releasing the owner is safe. */
using RuntimeProgress = std::variant<RuntimeWake, Status>;

} // namespace FlowUi::detail
