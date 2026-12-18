#pragma once

/** @file
 * @brief Checked developer operations on a managed application.
 */

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE
#include <functional>
#include <vector>

#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Service/windows/DevSnapshotTypes.hpp"
#include "devSystems/DevAppIntegration.hpp"

namespace FlowUi {
class AppService;
class UiManager;

namespace devSystems {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
namespace agentic {
class AgenticWorkflowService;
}

/**
 * @brief Borrow the application-owned evidence coordinator.
 *
 * Mutations are admitted at application safe points.
 * @return Borrowed reference or a checked lookup error.
 */
[[nodiscard]] Result<std::reference_wrapper<agentic::AgenticWorkflowService>>
agentic_workflow(AppService& app) noexcept;
/** @brief Inspect the application's agentic service. */
[[nodiscard]] Result<std::reference_wrapper<const agentic::AgenticWorkflowService>>
agentic_workflow(const AppService& app) noexcept;
#endif

/** @brief Queue a manual developer-interface toggle, equivalent to its panel shortcut. */
void request_dev_interface_toggle(AppService& app) noexcept;

/** @brief Validate capture intent and queue a performance capture against ready services. */
[[nodiscard]] Status
request_dev_performance_capture(AppService& app,
								const PerformanceCaptureSettings& settings) noexcept;

/**
 * @brief Borrow development timing monitoring and retained reports.
 * @return Borrowed reference valid for the application lifetime, or a checked lookup error.
 */
[[nodiscard]] Result<std::reference_wrapper<DevMonitoringAndReporting>>
devMonitoring(AppService& app) noexcept;
/** @brief Borrow immutable development timing, memory, and error reporting services. */
[[nodiscard]] Result<std::reference_wrapper<const DevMonitoringAndReporting>>
devMonitoring(const AppService& app) noexcept;

/**
 * @brief Borrow the development schema catalogue, discovery, and publication service.
 * @return Borrowed reference valid for the application lifetime, or a checked lookup error.
 */
[[nodiscard]] Result<std::reference_wrapper<DevTooling>> devTooling(AppService& app) noexcept;
/** @brief Borrow immutable development schema and catalogue access. */
[[nodiscard]] Result<std::reference_wrapper<const DevTooling>>
devTooling(const AppService& app) noexcept;

/**
 * @brief Borrow a live window’s UI manager for developer observation and replay.
 *
 * Use the UI manager supplied by the builder for ordinary UI construction.
 * @return A reference tied to the window’s lifetime or a checked lookup error.
 */
[[nodiscard]] Result<std::reference_wrapper<UiManager>> devUi(AppService& app,
															  WindowId window) noexcept;
/**
 * @brief Borrow a live window’s UI manager for read-only observation.
 * @return A reference valid until window retirement or a checked lookup error.
 */
[[nodiscard]] Result<std::reference_wrapper<const UiManager>> devUi(const AppService& app,
																	WindowId window) noexcept;

/** @brief Copy the live window metadata in window identity order. */
[[nodiscard]] Result<std::vector<DevWindowInfo>> devWindowSnapshot(const AppService& app) noexcept;
/** @brief Copy viewport metadata for one live window in key order. */
[[nodiscard]] Result<std::vector<DevViewportInfo>> devViewportSnapshot(const AppService& app,
																	   WindowId window) noexcept;

/**
 * @brief Request an immutable copy on the viewport’s next natural render.
 *
 * Acceptance records the request. The viewport can remain pending until it renders. Inspect
 * devViewportSnapshot() before retaining a completed texture.
 */
[[nodiscard]] Status request_dev_viewport_capture(AppService& app, WindowId window,
												  ResourceKey key) noexcept;
/** @brief Release an observation cache while preserving its source producer. */
void release_dev_viewport_capture(AppService& app, WindowId window, ResourceKey key) noexcept;
/** @brief Own an independent binding of a completed immutable copy. */
[[nodiscard]] Result<TextureHandle>
retain_dev_viewport_capture(AppService& app, WindowId window, ResourceKey key,
							TextureHandle expectedCapture) noexcept;
/** @brief Release a binding returned by retain_dev_viewport_capture(). */
[[nodiscard]] Status release_dev_viewport_capture_texture(AppService& app,
														  TextureHandle texture) noexcept;

/**
 * @brief Return the latest owned semantic packet from an accepted rendering submission.
 *
 * The retained resources remain ordered through the renderer's submission authority.
 * @return An empty replay source until an accepted submission publishes the requested packet.
 */
[[nodiscard]] DevUiReplaySource devUiReplaySource(AppService& app, WindowId window) noexcept;
/**
 * @brief Request semantic replay of the supplied Clay subtree IDs on the next accepted submission.
 * @return Success when the request is stored, or a checked window or storage error.
 */
[[nodiscard]] Status requestDevUiReplay(AppService& app, WindowId window, uint64_t requestKey,
										std::span<const uint32_t> clayCommandIds,
										Clay_BoundingBox sourceRootBounds) noexcept;

} // namespace devSystems
} // namespace FlowUi
#endif
