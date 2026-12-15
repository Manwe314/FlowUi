#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"
#include <cstdint>
#include <vector>

namespace FlowUi::detail::webgl {
class WebGlViewportController;
class RendererService;
class WebGlViewportPreparedFrame;
/** Stable identity of the canvas device. */
struct WebGlDeviceContext {
	uint64_t domainIdentity = 0;
	uint64_t deviceEpoch = 1;
};
/** Scratch retained across frames for the storage binding plan. */
struct WebGlUiEncoder {
	std::vector<TextureHandle> colorTextures;
	WindowId windowId = InvalidWindowId;
};
/** Borrow of the current frame for common viewport passes. */
struct WebGlCommandContext {
	RendererService* service = nullptr;
	WindowId window = InvalidWindowId;
	uint32_t frameSlot = 0;
};
} // namespace FlowUi::detail::webgl
namespace FlowUi::detail::renderer {
using ActiveDeviceContext = detail::webgl::WebGlDeviceContext;
using ActiveUiEncoder = detail::webgl::WebGlUiEncoder;
using ActiveCommandBuffer = detail::webgl::WebGlCommandContext*;
using ActiveViewportController = detail::webgl::WebGlViewportController;
} // namespace FlowUi::detail::renderer
