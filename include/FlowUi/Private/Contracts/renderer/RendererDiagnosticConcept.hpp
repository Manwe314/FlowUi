#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererRuntimeTypes.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include <concepts>

namespace FlowUi::devSystems {
class DevMonitoringAndReporting;
class DevTimingRecorder;
class DevGpuTiming;
class MemorySampleSink;
namespace agentic::frame_capture {
struct AgenticFrameCaptureRequest;
}
} // namespace FlowUi::devSystems

namespace FlowUi::detail::renderer {

/** Exact configured monitoring integration; unsupported native measurements remain explicit quality
 * facts. */
template <typename Renderer>
concept RendererDiagnosticConcept =
	requires(Renderer& renderer, const Renderer& observed) {
		{ renderer.configureDiagnostics(false, false) } noexcept -> std::same_as<void>;
		{ observed.hardwareSnapshot() } noexcept -> std::same_as<RendererHardwareSnapshot>;
	}
#if FLOWUI_CONFIG_DEV_MODE
	&&
	requires(Renderer& renderer, typename Renderer::WindowState& window,
			 devSystems::DevMonitoringAndReporting& monitoring,
			 devSystems::DevTimingRecorder& recorder, devSystems::DevGpuTiming& timing,
			 const storage::SubmissionToken& receipt, WindowId windowId, uint64_t firstTick,
			 uint64_t endTick, bool collectTimings, bool completeReadbacks) {
		{ renderer.initializeDiagnostics(monitoring, recorder) } noexcept -> std::same_as<Status>;
		{
			renderer.markObservationSubmitted(window, receipt, monitoring)
		} noexcept -> std::same_as<Status>;
		{
			renderer.progressObservations(window, windowId, timing, firstTick, endTick,
										  collectTimings, completeReadbacks)
		} noexcept -> std::same_as<Result<uint64_t>>;
	}
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	&&
	requires(const Renderer& renderer, const typename Renderer::WindowState& window,
			 devSystems::MemorySampleSink& sink, const typename Renderer::PreparedFrame* prepared) {
		{ renderer.appendDomainMemorySamples(sink) } noexcept -> std::same_as<void>;
		{
			renderer.appendWindowMemorySamples(window, sink, prepared)
		} noexcept -> std::same_as<void>;
	}
#endif
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	&&
	requires(Renderer& renderer, const Renderer& observed, typename Renderer::WindowState& window,
			 WindowId windowId, uint32_t frameSlot, bool enabled,
			 const devSystems::agentic::frame_capture::AgenticFrameCaptureRequest& request) {
		{ renderer.configureReadback(enabled) } noexcept -> std::same_as<Status>;
		{ renderer.beginReadback(window, windowId, request) } noexcept -> std::same_as<Status>;
		{ renderer.cancelReadback(windowId, frameSlot) } noexcept -> std::same_as<void>;
		{ renderer.quarantineReadback(window, windowId) } noexcept -> std::same_as<void>;
		{ observed.readbackSnapshot() } noexcept -> std::same_as<RendererReadbackSnapshot>;
	}
#endif
;

} // namespace FlowUi::detail::renderer
