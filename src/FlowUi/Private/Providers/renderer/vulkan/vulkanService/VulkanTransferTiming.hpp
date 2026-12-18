#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
#include <vulkan/vulkan.h>
#include <utility>

struct VulkanContext;

namespace FlowUi::detail::renderer {

/**
 * Attach the timing plan to the synchronous upload preparation call. Restrict it to this thread
 * and Vulkan domain because storage also prepares transfers outside renderer queue admission.
 */
class VulkanTransferTiming final {
public:
	using Callback = void (*)(void*, VkCommandBuffer) noexcept;
	VulkanTransferTiming(VulkanContext& context, void* plan, Callback begin, Callback end) noexcept
		: context_(context), plan_(plan), begin_(begin), end_(end),
		  previous_(std::exchange(current_, this)) {}
	~VulkanTransferTiming() noexcept { current_ = previous_; }
	VulkanTransferTiming(const VulkanTransferTiming&) = delete;
	VulkanTransferTiming& operator=(const VulkanTransferTiming&) = delete;

	/** Begin the attached plan in the upload's own command buffer. */
	static void begin(VulkanContext& context, VkCommandBuffer command) noexcept {
		if (current_ && &current_->context_ == &context)
			current_->begin_(current_->plan_, command);
	}

	/** End the plan within the matching command buffer. */
	static void end(VulkanContext& context, VkCommandBuffer command) noexcept {
		if (current_ && &current_->context_ == &context)
			current_->end_(current_->plan_, command);
	}

private:
	VulkanContext& context_;
	void* plan_;
	Callback begin_;
	Callback end_;
	VulkanTransferTiming* previous_;
	static inline thread_local VulkanTransferTiming* current_ = nullptr;
};

} // namespace FlowUi::detail::renderer
#endif
