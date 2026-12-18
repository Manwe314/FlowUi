#pragma once

#include <cstdint>

namespace FlowUi {

/** @brief Maximum number of in-flight slots allowed by the renderer contract.
 * @ingroup flowui_config
 */
inline constexpr uint32_t maximumRendererFramesInFlight = 8u;

/** @addtogroup flowui_config
 * @{
 */

/** @brief When the selected renderer can report readiness during startup.
 *
 * An explicit choice must match the provider manifest or run() rejects the launch.
 * A callback host can accept a run before either model starts initialization.
 */
enum class RendererInitializationModel : std::uint8_t {
	Immediate, /**< Successful initialization leaves the renderer ready to use. */
	Deferred, /**< Startup may need later host turns to reach readiness or report failure. */
	ProviderDefault /**< Adopt the package model, immediate for Vulkan and deferred for WebGL. */
};

/** @brief Presentation mode requested for the presentation target. */
enum class PresentMode : std::uint8_t {
	Fifo,	  /**< Queue presentation for vertical synchronization. */
	Mailbox,  /**< Present the newest queued image at vertical synchronization when supported. */
	Immediate /**< Present without waiting for vertical synchronization when supported. */
};

/**
 * @brief Device, presentation and frame scheduling preferences for the selected renderer.
 *
 * The provider interprets these preferences within its capabilities.
 */
struct RendererConfig {
	/** ProviderDefault uses the readiness model supplied by the selected renderer.
	 */
	RendererInitializationModel initializationModel = RendererInitializationModel::ProviderDefault;
	/** Presentation preference. Vulkan can fall back to FIFO when the requested mode is unavailable.
	 */
	PresentMode presentMode = PresentMode::Fifo;

	/** @brief Number of frame resource slots; zero and unsupported counts are rejected. */
	uint32_t framesInFlight = 2;
	/** @brief Request validation when available. Vulkan also requires vulkan::Options::enableValidation. */
	bool enableValidation = true;

	/** @brief Request debug messages when available. Vulkan also requires vulkan::Options::enableDebugUtils. */
	bool enableDebugUtils = true;

	/** @brief Prefer a discrete GPU when selecting a physical device. */
	bool preferDiscreteGPU = true;
};

/** @} */

} // namespace FlowUi
