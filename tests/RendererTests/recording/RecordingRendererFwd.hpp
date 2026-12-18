#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include <cstdint>
#include <span>

namespace FlowUi::devSystems {
class MemorySampleSink;
}
namespace FlowUi::test::recording_resources {
class RecordingViewportController;
class RendererService;
class RecordingViewportPreparedFrame;
/** CPU execution roots for the deterministic recording device. */
struct RecordingDeviceContext {
	uint64_t domainIdentity = 0;
	uint64_t deviceEpoch = 1;
#if defined(FLOWUI_TEST_CPU_NATIVE_VIEWPORT)
	RendererService* nativeViewportService = nullptr;
#endif
};
/** Measured CPU recording counters used by developer observations. */
struct RecordingUiEncoder {
	uint64_t preparedFrames = 0;
	uint64_t preparedPrimitives = 0;
	uint64_t preparedClipIntervals = 0;
	WindowId windowId = InvalidWindowId;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink,
								const RecordingViewportPreparedFrame* prepared) const noexcept;
#endif
};
/** A selected CPU recording context; this never represents a graphics API command buffer. */
struct RecordingCommandContext {
	RendererService* service = nullptr;
	WindowId window = InvalidWindowId;
	uint32_t frameSlot = 0;
};
} // namespace FlowUi::test::recording_resources
namespace FlowUi::detail::renderer {
using ActiveDeviceContext = test::recording_resources::RecordingDeviceContext;
using ActiveUiEncoder = test::recording_resources::RecordingUiEncoder;
using ActiveCommandBuffer = test::recording_resources::RecordingCommandContext*;
using ActiveViewportController = test::recording_resources::RecordingViewportController;
} // namespace FlowUi::detail::renderer
