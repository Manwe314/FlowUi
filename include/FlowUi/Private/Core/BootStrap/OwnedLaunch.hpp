#pragma once

#include <memory>
#include <optional>
#include <type_traits>
#include <vector>

#include "FlowUi/Private/Contracts/application/RunAdmission.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererInitializationConfig.hpp"
#include "FlowUi/Public/Contracts/application/AppCallbacks.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/AppConfig.hpp"

namespace FlowUi::detail {

/** Cold launch data shared by portable and typed native submission. */
struct OwnedLaunch {
	std::optional<RunAdmission> admission;
	AppConfig config;
	WindowBuild initialBuild;
	AppSetup setup;
	std::unique_ptr<renderer::RendererInitializationConfig> rendererOverride;
	std::vector<std::vector<std::byte>> startupFontBytes;
#if FLOWUI_CONFIG_DEV_MODE
	std::vector<char> startupFontName{};
#endif
};

static_assert(std::is_nothrow_move_constructible_v<AppConfig>);
static_assert(std::is_nothrow_move_constructible_v<WindowBuild>);
static_assert(std::is_nothrow_move_constructible_v<AppSetup>);
static_assert(std::is_nothrow_move_constructible_v<OwnedLaunch>);

[[nodiscard]] Status validateManagedWindowConfig(const WindowConfig& config) noexcept;
[[nodiscard]] RunResult startOwnedLaunch(OwnedLaunch&& launch) noexcept;
[[nodiscard]] RunResult
submitRunWithRendererOptions(RunAdmission&& admission, const AppConfig& config, WindowBuild&& build,
							 AppSetup&& setup,
							 renderer::RendererInitializationConfig&& initialization) noexcept;

} // namespace FlowUi::detail
