#pragma once

#include <memory>

#include "FlowUi/Public/Core/application/RunResult.hpp"

namespace FlowUi::detail {

class AppRuntime;
struct OwnedLaunch;

/** Validate and own launch inputs without acquiring native providers. */
[[nodiscard]] Result<std::unique_ptr<AppRuntime>> prepare(OwnedLaunch&& launch) noexcept;
/** Bind the owner thread and transfer the cold owner to the selected host driver. */
[[nodiscard]] RunResult attach(std::unique_ptr<AppRuntime> runtime) noexcept;

} // namespace FlowUi::detail
