#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
#include "devSystems/devAgenticWorkflow/AgenticImage.hpp"
#include <cstdint>

namespace FlowUi::devSystems::agentic::frame_capture {
/**
 * @brief Per-frame image selection and readback bounds, copied before recording GPU commands.
 * Completion callbacks run after fence retirement; their borrowed owner must remain valid.
 */
struct AgenticFrameCaptureRequest {
	/** @brief Copied exact producer/frame metadata to attach to completed image readback. */
	AgenticCompletedImage stamp;
	/** @brief Borrowed completion sink invoked with owned RGB bytes after the frame fence retires.
	 */
	Status (*completed_image)(void* owner, AgenticCompletedImage&& image) noexcept = nullptr;
	/** @brief Borrowed callback owner; it must remain valid until all pending callbacks finish. */
	void* owner = nullptr;
	/** @brief Maximum retained GPU readback buffer bytes for frame capture. */
	std::uint64_t maximum_readback_bytes = 67108864u;
	/** @brief Maximum image count admitted within the configured capture bounds. */
	std::uint32_t maximum_images = 16u;
	/** @brief Whether capture requests include the native window image. */
	bool capture_window = true;
	/** @brief Whether capture requests include viewport image sources. */
	bool capture_viewports = true;
};

} // namespace FlowUi::devSystems::agentic::frame_capture
#endif
