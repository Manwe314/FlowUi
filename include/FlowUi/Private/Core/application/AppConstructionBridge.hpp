#pragma once
#include "FlowUi/Private/Core/providerSelection/renderer/RendererInitializationConfig.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownTypes.hpp"
#include "FlowUi/Public/Core/application/App.hpp"
namespace FlowUi::detail {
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
#if FLOW_UI_DEV_MODE
	/** Exercise the real replay-storage borrow barrier while the App owner remains alive. */
	[[nodiscard]] static Status
	withReplayStorageBorrow(App& app, void* state, void (*whileBorrowed)(void*) noexcept) noexcept;
#endif
	/** Arm a private allocation-boundary failure after a candidate has acquired its native owners.
	 */
	[[nodiscard]] static Status
	setWindowRegistrationFailureCountdown(App& app, uint32_t checkpoints) noexcept;
};
} // namespace FlowUi::detail
