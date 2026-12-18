#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/RunResult.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorPolicy.hpp"

namespace FlowUi::detail {

/** Exclusive launch reservation. Its lifetime includes destruction of retained callbacks. */
class RunAdmission {
public:
	RunAdmission(const RunAdmission&) = delete;
	RunAdmission& operator=(const RunAdmission&) = delete;
	RunAdmission(RunAdmission&& other) noexcept : held_(std::exchange(other.held_, false)) {}
	RunAdmission& operator=(RunAdmission&&) = delete;
	~RunAdmission() noexcept;

private:
	friend Result<RunAdmission> reserveManagedLaunch() noexcept;
	RunAdmission() noexcept = default;
	bool held_ = true;
};

[[nodiscard]] Result<RunAdmission> reserveManagedLaunch() noexcept;

/** Report a rejected launch while its caller-owned observer is available. */
void reportLaunchError(const ErrorObserverConfig& config, FlowUiError error) noexcept;

/** Distinguish compiled launch entries across independently configured packages. */
template <std::uint64_t identity>
struct RunAbiTag final {};
using SelectedRunAbi = RunAbiTag<FLOWUI_CONFIG_ABI_ID>;

} // namespace FlowUi::detail
