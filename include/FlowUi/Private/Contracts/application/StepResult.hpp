#pragma once

#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

#include <concepts>
#include <cstdint>
#include <type_traits>

namespace FlowUi::detail {

/** Pending retains the operation and its inputs. Only Ready commits its success. */
enum class RuntimeStep : std::uint8_t { Pending, Ready };

/** Preserve the immediate Status boundary. Deferred providers must return Ready explicitly. */
template <bool mayDefer>
using StepResult = Result<std::conditional_t<mayDefer, RuntimeStep, void>>;

static_assert(std::same_as<StepResult<false>, Status>);
static_assert(std::same_as<StepResult<true>, Result<RuntimeStep>>);

/** Test for a successful yield. Check and propagate errors separately before committing. */
template <class Value>
	requires(std::same_as<Value, void> || std::same_as<Value, RuntimeStep>)
[[nodiscard]] bool isPending(const Result<Value>& result) noexcept {
	if constexpr (std::same_as<Value, RuntimeStep>)
		return result && *result == RuntimeStep::Pending;
	else
		return false;
}

} // namespace FlowUi::detail
