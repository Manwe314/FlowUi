#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTimingZone.hpp"

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
#include <vulkan/vulkan.h>

namespace FlowUi::detail::renderer {

/**
 * Measure one native CPU call and close the scope before observing its result or performing
 * recovery. Both successful acquisition results carry an ordinary elapsed measurement.
 */
template <typename Call>
[[nodiscard]] VkResult timeVulkanCall(devSystems::DevTimingRecorder* recorder, WindowId window,
									const devSystems::TimingZoneDescriptor& descriptor,
									Call&& call) noexcept {
	if (!recorder)
		return call();
	devSystems::ManualTimingZone zone(*recorder, descriptor,
		window == InvalidWindowId ? devSystems::TimingEntityRef{}
								 : devSystems::TimingEntityRef::window(window));
	const auto result = call();
	auto flags = devSystems::TimingRecordFlag::Incomplete;
	if (result == VK_SUCCESS || result == VK_SUBOPTIMAL_KHR)
		flags = devSystems::TimingRecordFlag::Completed;
	else if (result == VK_ERROR_OUT_OF_DATE_KHR)
		flags = devSystems::TimingRecordFlag::OutOfDate;
	zone.end(flags);
	return result;
}

} // namespace FlowUi::detail::renderer

#define FLOWUI_VULKAN_TIMED_CALL(recorder, window, category, role, name, ...)         \
	::FlowUi::detail::renderer::timeVulkanCall(                                      \
		recorder, window, ::FlowUi::devSystems::makeTimingDescriptor(                \
			::FlowUi::devSystems::TimingCategory::category,                          \
			::FlowUi::devSystems::TimingZoneRole::role, name),                       \
		[&]() noexcept { return (__VA_ARGS__); })
#else
#define FLOWUI_VULKAN_TIMED_CALL(recorder, window, category, role, name, ...) (__VA_ARGS__)
#endif

#define FLOWUI_VULKAN_WAIT(recorder, window, name, ...)                              \
	FLOWUI_VULKAN_TIMED_CALL(recorder, window, Wait, Wait, name, __VA_ARGS__)

#define FLOWUI_VULKAN_SUBMIT(recorder, window, name, ...)                            \
	FLOWUI_VULKAN_TIMED_CALL(recorder, window, RendererCpu, Work, name, __VA_ARGS__)
