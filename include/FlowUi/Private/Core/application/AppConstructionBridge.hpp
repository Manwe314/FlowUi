#pragma once
#include "FlowUi/Private/Core/providerSelection/renderer/RendererInitializationConfig.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownTypes.hpp"
#include "FlowUi/Public/Core/application/App.hpp"
namespace FlowUi::detail {
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_ERROR_LEVEL >= 2
namespace renderer {
struct RuntimeEvent;
}
#endif
/** Fixed construction bridge keeps selected option types out of the ordinary public App surface. */
struct AppConstructionBridge {
	[[nodiscard]] static Result<App>
	create(const AppConfig& configuration,
		   const renderer::RendererInitializationConfig& initialization) noexcept;
	/** Private lifecycle verification/embedding boundary; never reopens a stopped App. */
	[[nodiscard]] static Result<renderer::TerminalReleasePermit> prepareCleanup(App& app) noexcept;
	/** Finish one prepared terminal release; failures retain all unfinished owners. */
	[[nodiscard]] static Status disposeCleanup(App& app,
											   renderer::TerminalReleasePermit&& permit) noexcept;
	/** Observe terminal evidence on the owner thread without acquiring disposal authority. */
	[[nodiscard]] static Result<renderer::TerminalReleaseSnapshot>
	terminalReleaseSnapshot(const App& app) noexcept;
	/** Allow an explicit native extension to reach the selected service on the owning thread. */
	[[nodiscard]] static Result<std::reference_wrapper<renderer::ActiveRendererManifest::Service>>
	viewportRenderer(App& app, bool requireIdle = false) noexcept;
	[[nodiscard]] static Result<std::reference_wrapper<const renderer::ActiveRendererManifest::Service>>
	viewportRenderer(const App& app) noexcept;
	/** Execute or retry certified App shutdown without exporting its disposal permit. */
	[[nodiscard]] static Status shutdown(App& app) noexcept;
#if FLOW_UI_DEV_MODE
	/** Exercise the real replay-storage borrow barrier while the App owner remains alive. */
	[[nodiscard]] static Status
	withReplayStorageBorrow(App& app, void* state, void (*whileBorrowed)(void*) noexcept) noexcept;
#endif
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_ERROR_LEVEL >= 2
	/** Visit a bounded delivery-tick slice; false means one or more matching records were unavailable. */
	[[nodiscard]] static Result<bool>
	visitRendererEvents(const App& app, uint64_t firstAppTick, uint64_t endAppTickExclusive,
						void* state, bool (*visit)(void*, uint64_t, const renderer::RuntimeEvent&)) noexcept;
#endif
	/** Arm a private allocation-boundary failure after a candidate has acquired its native owners.
	 */
	[[nodiscard]] static Status
	setWindowRegistrationFailureCountdown(App& app, uint32_t checkpoints) noexcept;
};
} // namespace FlowUi::detail
