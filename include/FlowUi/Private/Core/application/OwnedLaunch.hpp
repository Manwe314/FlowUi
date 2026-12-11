#pragma once

#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#include "FlowUi/Private/Core/providerSelection/renderer/RendererInitializationConfig.hpp"
#include "FlowUi/Public/Contracts/application/AppCallbacks.hpp"
#include "FlowUi/Public/Core/configuration/AppConfig.hpp"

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

/** Cold launch data shared by portable and typed native submission. */
struct OwnedLaunch {
	std::optional<RunAdmission> admission;
	AppConfig config;
	WindowBuild initialBuild;
	AppSetup setup;
	std::unique_ptr<renderer::RendererInitializationConfig> rendererOverride;
	std::vector<std::vector<std::byte>> startupFontBytes;
};

static_assert(std::is_nothrow_move_constructible_v<OwnedLaunch>);

[[nodiscard]] Status validateManagedWindowConfig(const WindowConfig& config) noexcept;
[[nodiscard]] Status startOwnedLaunch(OwnedLaunch&& launch) noexcept;
[[nodiscard]] Status submitRunWithRendererOptions(
	const AppConfig& config, WindowBuild build, AppSetup setup,
	const renderer::RendererInitializationConfig& initialization) noexcept;

/** Route a launch failure when the runtime's observer does not yet exist. */
void reportLaunchError(const ErrorObserverConfig& config, FlowUiError error) noexcept;

} // namespace FlowUi::detail
