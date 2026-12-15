#pragma once

#include "FlowUi/Private/Contracts/renderer/RenderPacket.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace FlowUi::detail::storage {
struct BindingHotRecord;
}

namespace FlowUi::detail::webgl {

struct Backing;

/** Present ordered FlowUi packets to a single browser-owned WebGL 2 canvas. */
class WebGlCanvas final {
public:
	WebGlCanvas() noexcept = default;
	WebGlCanvas(const WebGlCanvas&) = delete;
	WebGlCanvas& operator=(const WebGlCanvas&) = delete;
	~WebGlCanvas() noexcept;

	/** Create the graphics context and compile the packet and presentation shaders. */
	[[nodiscard]] Status initialize(const char* selector) noexcept;
	/** Consume the leased bindings synchronously and present a complete frame. */
	[[nodiscard]] Status draw(std::span<const render::RenderPacket> layers, PixelExtent extent,
							  std::span<const storage::BindingHotRecord> bindings,
							  float coverageWidthScale, bool analyticCoverage) noexcept;
	/** Update a common viewport publication without touching the displayed canvas. */
	[[nodiscard]] Status drawOffscreen(const render::RenderPacket& packet,
									   std::span<const storage::BindingHotRecord> bindings,
									   const std::array<float, 4>& clearColor,
									   const Backing& destination) noexcept;

private:
	[[nodiscard]] Status renderLayers(std::span<const render::RenderPacket> layers,
									  PixelExtent extent,
									  std::span<const storage::BindingHotRecord> bindings,
									  float coverageScale, const std::array<float, 4>& clearColor,
									  bool topDownReadback) noexcept;

	struct Instance {
		render::RenderRect bounds;
		render::RenderRect clip;
		render::UvRect uv;
		std::array<float, 4> radii;
		std::array<float, 4> borderOrMask;
		std::array<float, 4> material;
		std::uint32_t color;
	};

	std::vector<Instance> instances_;
	PixelExtent surfaceExtent_{};
	std::uintptr_t context_ = 0;
	unsigned packetProgram_ = 0;
	unsigned presentProgram_ = 0;
	unsigned vertexBuffer_ = 0;
	unsigned vertexArray_ = 0;
	unsigned surface_ = 0;
	unsigned framebuffer_ = 0;
	unsigned solidTexture_ = 0;
	int extentUniform_ = -1;
	int coverageUniform_ = -1;
};

} // namespace FlowUi::detail::webgl
