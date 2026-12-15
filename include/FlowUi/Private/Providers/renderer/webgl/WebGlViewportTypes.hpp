#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlGraphicsTypes.hpp"
#include "FlowUi/Private/Providers/renderer/webgl/WebGlRendererFwd.hpp"
#include <memory>
#include <utility>
#include <vector>

namespace FlowUi::detail::webgl {

struct WebGlViewportImageResource {
	detail::storage::ImageHandle image{};
	detail::storage::ImageViewHandle view{};
	uint64_t pendingFrameEpoch = 0;
	uint64_t contentRevision = 0;
	uint64_t pendingPreservedContentRevision = 0;
	uint32_t width = 0, height = 0;
	bool initialized = false;
	ImageAccess layout = ImageAccess::Undefined;
	ImageAccess pendingLayout = ImageAccess::Undefined;
};

/** One frame-local CPU command-stream identity, owned by its target generation. */
struct WebGlViewportFrameCommands {
	uint64_t generation = 0;
	uint32_t frameSlot = 0;
};

struct WebGlViewportTargetGeneration {
	std::vector<WebGlViewportImageResource> images;
	std::vector<WebGlViewportFrameCommands> commands;
	std::vector<TextureHandle> textures;
	uint64_t generation = 0;
};

/** Immutable semantic packet borrow enclosed by its storage frame read lease. */
class WebGlViewportPreparedFrame {
public:
	WebGlViewportPreparedFrame() noexcept = default;
	WebGlViewportPreparedFrame(WebGlViewportPreparedFrame&& other) noexcept
		: packet(std::exchange(other.packet, {})), epoch(std::exchange(other.epoch, 0)),
		  instanceCount(std::exchange(other.instanceCount, 0)),
		  originatingFrameSlot(other.originatingFrameSlot) {}
	WebGlViewportPreparedFrame& operator=(WebGlViewportPreparedFrame&& other) noexcept {
		if (this != &other) {
			packet = std::exchange(other.packet, {});
			epoch = std::exchange(other.epoch, 0);
			instanceCount = std::exchange(other.instanceCount, 0);
			originatingFrameSlot = other.originatingFrameSlot;
		}
		return *this;
	}
	WebGlViewportPreparedFrame(const WebGlViewportPreparedFrame&) = delete;
	WebGlViewportPreparedFrame& operator=(const WebGlViewportPreparedFrame&) = delete;
	detail::render::RenderPacket packet{};
	uint64_t epoch = 0;
	uint32_t instanceCount = 0;
	uint32_t originatingFrameSlot = 0;
};

/** WebGL viewport payloads for the shared planner. */
struct WebGlViewportTypes {
	using ImageResource = WebGlViewportImageResource;
	using FrameCommands = WebGlViewportFrameCommands;
	using TargetGeneration = WebGlViewportTargetGeneration;
	using Encoder = WebGlUiEncoder;
	using PreparedFrame = WebGlViewportPreparedFrame;
};
} // namespace FlowUi::detail::webgl
