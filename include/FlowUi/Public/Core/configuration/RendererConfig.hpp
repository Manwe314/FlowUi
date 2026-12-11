#pragma once

#include <cstdint>

namespace FlowUi {

/** Bounded baseline scheduling capacity accepted by the current renderer contract. */
inline constexpr uint32_t maximumRendererFramesInFlight = 8u;

/** Readiness model supplied by the build-selected renderer package. */
enum class RendererInitializationModel : std::uint8_t { Immediate, Deferred, ProviderDefault };

/** @addtogroup flowui_config
 * @{
 */

/** @brief Presentation mode requested for the presentation target. */
enum class PresentMode : std::uint8_t {
	Fifo,	  /**< Queue presentation for vertical synchronization. */
	Mailbox,  /**< Present the newest queued image at vertical synchronization when supported. */
	Immediate /**< Present without waiting for vertical synchronization when supported. */
};

/**
 * Device, swapchain, and frame scheduling defaults consumed at renderer initialization.
 * Availability-dependent preferences may fall back; rendering uses one sample per pixel.
 */
struct RendererConfig {
	/** ProviderDefault uses the readiness model supplied by the selected renderer.
	 */
	RendererInitializationModel initializationModel = RendererInitializationModel::ProviderDefault;
	/** Preferred presentation mode; unsupported modes fall back to FIFO (vertical synchronization).
	 */
	PresentMode presentMode = PresentMode::Fifo;

	/** @brief Number of frame resource slots; zero and unsupported counts are rejected. */
	uint32_t framesInFlight = 2;
	/** @brief Enable provider validation when they are available. */
	bool enableValidation = true;

	/** @brief Enable provider debug messages when available. */
	bool enableDebugUtils = true;

	/** @brief Prefer a discrete GPU when selecting a physical device. */
	bool preferDiscreteGPU = true;
};

/** @} */

} // namespace FlowUi
