#pragma once

#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include <cstddef>
#include <span>

namespace FlowUi {
class ViewPortManager;

namespace cpu {
/** Native execution facts for the SDK-free CPU test profile. */
struct NativeResources {
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
};

/** A writable transient RGBA8 surface with the byte stride of each row. */
struct NativeViewportContext {
	std::span<std::byte> pixels;
	size_t rowStride = 0;
	PixelExtent extent{};
};

using NativeViewportCallback = detail::renderer::OwnedViewportCallback<NativeViewportContext>;

/** Observe the live CPU graphics domain for this window. */
[[nodiscard]] Result<NativeResources> getNativeResources(const ViewPortManager& manager) noexcept;
/** Register an owned CPU callback with the shared viewport planner. */
[[nodiscard]] Result<bool> createNativeViewport(ViewPortManager& manager, ResourceKey key,
	const NativeViewportUiSettings& settings, NativeViewportCallback callback) noexcept;
} // namespace cpu
} // namespace FlowUi
