#include "FlowUi/Private/Providers/application/native/NativeOrchestrator.hpp"

#include "FlowUi/Private/Core/application/AppRuntime.hpp"

namespace FlowUi::detail {

RunResult NativeOrchestrator::drive(std::unique_ptr<Runtime> runtime) noexcept {
	auto opportunity = FrameOpportunity::None;
	while (true) {
		const auto progress = runtime->advance(opportunity);
		if (const auto* terminal = std::get_if<Status>(&progress)) {
			const auto result = RunCompleted{*terminal};
			runtime.reset();
			return result;
		}
		const auto& wake = std::get<RuntimeWake>(progress);
		if (wake.wantsVisualTurn) {
			opportunity = FrameOpportunity::Available;
		} else {
			// Native platform providers currently poll. Leave callback delivery in
			// the next input epoch and keep the idle poll interval bounded.
			const auto deadline = wake.maintenanceAt.value_or(
				std::chrono::steady_clock::now() + std::chrono::milliseconds(16));
			std::this_thread::sleep_until(deadline);
			opportunity = FrameOpportunity::None;
		}
	}
}

} // namespace FlowUi::detail
