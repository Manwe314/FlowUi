#pragma once

/** @file
 * @brief Application integration declarations for the optional development services.
 */

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE
#include <cstdint>
#include <memory>
#include <span>

#include "clay.h"

namespace FlowUi::detail::render {
struct RetainedRenderPacket;
}
namespace FlowUi::detail::manager_storage {
struct FontFrameView;
}
namespace FlowUi::detail::storage {
struct BindingHotRecord;
}

namespace FlowUi {

namespace devSystems {
class DevMonitoringAndReporting;
struct PerformanceCaptureSettings;
class DevTooling;

/**
 * @brief Immutable accepted-frame semantic replay for development previews.
 *
 * Shared publication ownership keeps exact image and glyph backing alive across source replacement.
 */
struct DevUiReplaySource {
	/** Immutable semantic replay and exact publication ownership; no native bindings are exposed.
	 */
	std::shared_ptr<const ::FlowUi::detail::render::RetainedRenderPacket> publication{};
	/** @brief Source root bounds in layout points used to transform the replay. */
	Clay_BoundingBox sourceRootBounds{};
	/** @brief Caller identity used to distinguish replay requests. */
	uint64_t requestKey = 0u;
	/** @brief Serial identifying the captured source publication. */
	uint64_t captureSerial = 0u;

	/** @brief Return whether an accepted semantic publication is present. */
	[[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(publication); }
};
} // namespace devSystems

} // namespace FlowUi
#endif
