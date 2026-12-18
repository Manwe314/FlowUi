#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "RecordingGraphicsTypes.hpp"
#include "RecordingRendererFwd.hpp"
#include <memory>
#include <utility>
#include <vector>

namespace FlowUi::test::recording_resources {

struct RecordingViewportImageResource {
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	uint64_t agentic_producer_app_tick = 0, agentic_producer_window_frame = 0;
	uint64_t agentic_producer_submission_serial = 0, agentic_content_revision = 0;
	uint64_t agentic_pending_app_tick = 0, agentic_pending_window_frame = 0,
			 agentic_pending_revision = 0;
	uint64_t agentic_pending_frame_epoch = 0;
#endif
	detail::storage::ImageHandle image{};
	detail::storage::ImageViewHandle view{};
	uint64_t pendingFrameEpoch = 0;
	uint64_t contentRevision = 0;
	uint64_t pendingPreservedContentRevision = 0;
	uint32_t width = 0, height = 0;
	bool initialized = false;
	RecordingImageAccess layout = RecordingImageAccess::Undefined;
	RecordingImageAccess pendingLayout = RecordingImageAccess::Undefined;
};

/** One frame-local CPU command-stream identity, owned by its target generation. */
struct RecordingViewportFrameCommands {
	uint64_t generation = 0;
	uint64_t recordedEpoch = 0;
	uint32_t frameSlot = 0;
};

struct RecordingViewportTargetGeneration {
	std::vector<RecordingViewportImageResource> images;
	std::vector<RecordingViewportFrameCommands> commands;
	std::vector<TextureHandle> textures;
	uint64_t generation = 0;
};

/** Immutable semantic packet borrow enclosed by its storage frame read lease. */
class RecordingViewportPreparedFrame {
public:
	RecordingViewportPreparedFrame() noexcept = default;
	RecordingViewportPreparedFrame(RecordingViewportPreparedFrame&& other) noexcept
		: packet(std::exchange(other.packet, {})), epoch(std::exchange(other.epoch, 0)),
		  instanceCount(std::exchange(other.instanceCount, 0)),
		  originatingFrameSlot(other.originatingFrameSlot) {}
	RecordingViewportPreparedFrame& operator=(RecordingViewportPreparedFrame&& other) noexcept {
		if (this != &other) {
			packet = std::exchange(other.packet, {});
			epoch = std::exchange(other.epoch, 0);
			instanceCount = std::exchange(other.instanceCount, 0);
			originatingFrameSlot = other.originatingFrameSlot;
		}
		return *this;
	}
	RecordingViewportPreparedFrame(const RecordingViewportPreparedFrame&) = delete;
	RecordingViewportPreparedFrame& operator=(const RecordingViewportPreparedFrame&) = delete;
	detail::render::RenderPacket packet{};
	uint64_t epoch = 0;
	uint32_t instanceCount = 0;
	uint32_t originatingFrameSlot = 0;
};

#if FLOWUI_CONFIG_DEV_MODE
struct RecordingViewportDevCapture {
	RecordingViewportImageResource image{};
	TextureHandle texture{};
	uint64_t source_generation = 0, source_frame = 0, submission = 0;
	uint32_t frame_slot = 0;
	detail::storage::PixelFormat format = detail::storage::PixelFormat::Undefined;
	bool recorded = false;
};
#endif

/** All associated viewport payloads belong to the same selected CPU graphics package. */
struct RecordingViewportTypes {
	using ImageResource = RecordingViewportImageResource;
	using FrameCommands = RecordingViewportFrameCommands;
	using TargetGeneration = RecordingViewportTargetGeneration;
	using Encoder = RecordingUiEncoder;
	using PreparedFrame = RecordingViewportPreparedFrame;
#if FLOWUI_CONFIG_DEV_MODE
	using DevCapture = RecordingViewportDevCapture;
#endif
};
} // namespace FlowUi::test::recording_resources
