#pragma once

#include <cstdint>

#include "FlowUi/Private/Contracts/resources/common/Rgba8Image.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

namespace FlowUi::detail::icon {

/** Positive authored or content dimensions; zero represents unavailable dimensions. */
struct IconDimensions {
	float width = 0.0f;
	float height = 0.0f;
};

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
/** Owned backing that the provider may report during synchronous rasterization. */
enum class IconRasterAllocation : uint8_t { Surface, Output };
#endif

/** Exact fitted raster dimensions, independent of core cache bucketing and atlas placement. */
struct IconRasterRequest {
	uint32_t width = 0;
	uint32_t height = 0;
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Borrowed context and callback. Zero bytes closes provider-owned backing. */
	void* allocationContext = nullptr;
	void (*observeAllocation)(void*, IconRasterAllocation, uint64_t) noexcept = nullptr;
#endif
};

} // namespace FlowUi::detail::icon
