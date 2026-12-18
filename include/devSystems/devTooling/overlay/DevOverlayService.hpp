#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <cstddef>
#include <memory>

#include "devSystems/devTooling/overlay/DevOverlayCommandBuffer.hpp"
#include "devSystems/devTooling/overlay/DevOverlayTypes.hpp"
#include "devSystems/devTooling/tree/DevTreeTypes.hpp"
namespace FlowUi::detail::manager_storage { struct FontFrameView; }
namespace FlowUi::detail::text {
class TextLayoutService;
}

namespace FlowUi::devSystems::tooling {

/**
 * @brief Renderer-only visual inspection sidecar.
 *
 * It does not own selection or input state.
 */
class DevOverlayService {
public:
	/** @brief Construct an empty overlay cache without allocating provider state. */
	DevOverlayService() noexcept;
	/** @brief Release the private text service after overlay consumers finish. */
	~DevOverlayService() noexcept;
	/** The private text service has a single owner. */
	DevOverlayService(const DevOverlayService&) = delete;
	/** The overlay cache can be moved but cannot be copied. */
	DevOverlayService& operator=(const DevOverlayService&) = delete;
	/** @brief Transfer the private cache without relocating its selected provider. */
	DevOverlayService(DevOverlayService&&) noexcept;
	/** @brief Transfer the private cache without relocating its selected provider. */
	DevOverlayService& operator=(DevOverlayService&&) noexcept;

	/** @brief Return retained overlay text-layout cache bytes. */
	[[nodiscard]] size_t memoryFootprintBytes() const noexcept;

	/**
	 * @brief Generate overlay primitives for a selection in the given snapshot and viewport.
	 *
	 * The caller owns outCommandBuffer. Optional renderCommands are borrowed only during this call.
	 */
	void generateOverlayCommands(
		const DevOverlaySelectionSpec& selection,
		const DevTreeSnapshot& treeSnapshot,
		float viewportWidth,
		float viewportHeight,
		DevOverlayCommandBuffer& outCommandBuffer,
		const Clay_RenderCommandArray* renderCommands = nullptr) noexcept;

	/** @brief Invalidate the prior packet and reserve visual backing; return the resource upper bound. */
	[[nodiscard]] Result<size_t>
	preparePacketBacking(DevOverlayCommandBuffer& commandBuffer) noexcept;
	/** @brief Emit sidecar visuals into a builder borrowing the ordinary frame resource context. */
	[[nodiscard]] Status
	emitPacket(DevOverlayCommandBuffer& commandBuffer,
			   const ::FlowUi::detail::manager_storage::FontFrameView& fontView,
			   float pointsToPixelsScale, float uiToFramebufferScaleX, float uiToFramebufferScaleY,
			   ::FlowUi::detail::render::CheckedPacketBuilder& builder) noexcept;

	/** @brief Compile overlay primitives into a standalone semantic packet using the ordinary text
	 * service. */
	[[nodiscard]] Status
	compilePacket(DevOverlayCommandBuffer& commandBuffer,
				  const ::FlowUi::detail::manager_storage::FontFrameView& fontView,
				  float pointsToPixelsScale, float uiToFramebufferScaleX,
				  float uiToFramebufferScaleY,
				  const ::FlowUi::detail::render::PacketTarget& target) noexcept;

private:
	std::unique_ptr<::FlowUi::detail::text::TextLayoutService> textLayoutService_;
};

} // namespace FlowUi::devSystems::tooling

#endif
