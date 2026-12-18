#pragma once
#include "devSystems/devMonitoringAndReporting/timing/DevGpuTiming.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
#include <vulkan/vulkan.h>
struct VulkanContext;
namespace FlowUi::detail::renderer { struct WorkReport; }
namespace FlowUi::devSystems {
/** One planned GPU timestamp pair within a reusable frame slot. */
struct GpuTimingZonePlan {
	/** Semantic entity attributed to this timing zone or correlation. */
	TimingEntityRef entity{};
	/** Stable timing descriptor identity; zero is unassigned. */
	TimingZoneTypeId typeId = 0u;
	/** Vulkan pipeline stage at which the beginning timestamp is written. */
	VkPipelineStageFlags2 beginStage = VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT;
	/** Vulkan pipeline stage at which the ending timestamp is written. */
	VkPipelineStageFlags2 endStage = VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT;
	/** Index of the query reserved for the beginning timestamp. */
	uint32_t beginQuery = 0u;
	/** Index of the query reserved for the ending timestamp. */
	uint32_t endQuery = 0u;
	/** Parent zone index within the submission plan; UINT32_MAX means root. */
	uint32_t parentZoneIndex = UINT32_MAX;
	/** Zero-based nesting depth within the producer stack or frame-slot plan. */
	uint8_t depth = 0u;
	/** Whether the ending timestamp has been recorded. */
	bool ended = false;
};

/**
 * Reusable renderer-owned query storage for one in-flight frame. Resolve completed submissions
 * before reusing its query pool.
 */
struct GpuTimingFrameSlot {
	/** Owned zone plans for the current frame-slot recording. */
	std::vector<GpuTimingZonePlan> zones{};
	/** Indices of currently open GPU zones in nesting order. */
	std::vector<uint32_t> activeZones{};
	/** Reusable storage for raw query values and availability results. */
	std::vector<uint64_t> queryResults{};
	/** Window and frame sequence associated with this evidence. */
	WindowFrameKey frame{};
	/** Vulkan timestamp query pool owned by the renderer frame slot. */
	VkQueryPool queryPool = VK_NULL_HANDLE;
	/** Application tick associated with this evidence; zero means unassigned. */
	AppTickId appTick = 0u;
	/** Renderer submission sequence associated with this evidence. */
	uint64_t submissionSerial = 0u;
	/** @var GpuTimingFrameSlot::device_identity
	 * Opaque device identity used to distinguish GPU timelines.
	 */
	/** @var GpuTimingFrameSlot::queue_identity
	 * Opaque queue identity used to distinguish GPU timelines.
	 */
	uint64_t device_identity = 0, queue_identity = 0;
	/** Accepted work and queue-lane provenance, available only after submission. */
	uint64_t deviceEpoch = 0, targetGeneration = 0, frameEpoch = 0, attemptIdentity = 0;
	WindowId window = InvalidWindowId;
	uint32_t completionLane = 0u;
	GpuTimingScope scope = GpuTimingScope::WindowFrame;
	/** Number of timestamps supported by the current query pool. */
	uint32_t queryCapacity = 0u;
	/** Number of query indices reserved for this recording. */
	uint32_t usedQueries = 0u;
	/** Vulkan queue family for the captured command buffer. */
	uint32_t queueFamilyIndex = UINT32_MAX;
	/** Whether commands are currently being recorded into this frame slot. */
	bool recording = false;
	/** Whether this slot has an outstanding submission awaiting resolution. */
	bool submitted = false;
	/** Whether zone detail exceeded the configured query capacity. */
	bool detailTruncated = false;
};

/** A single-use query owner retained with an independent renderer submission. */
struct VulkanIndependentGpuQueries {
	GpuTimingFrameSlot slot{};
	VkDevice device = VK_NULL_HANDLE;

	VulkanIndependentGpuQueries() noexcept = default;
	~VulkanIndependentGpuQueries() noexcept;
	VulkanIndependentGpuQueries(VulkanIndependentGpuQueries&& other) noexcept;
	VulkanIndependentGpuQueries& operator=(VulkanIndependentGpuQueries&& other) noexcept;
	VulkanIndependentGpuQueries(const VulkanIndependentGpuQueries&) = delete;
	VulkanIndependentGpuQueries& operator=(const VulkanIndependentGpuQueries&) = delete;

	/** Release query storage after submission completion or abandonment before queue admission. */
	void reset() noexcept;
};

/** Frame-slot-local token identifying a planned GPU timestamp pair. */
struct GpuTimingZoneToken {
	/** Zone plan index in the owning frame slot. */
	uint32_t planIndex = UINT32_MAX;
	/** Whether this token or edit scope was admitted and is still active. */
	bool active = false;

	/** Return whether this frame, token or thread attachment is valid and active. */
	[[nodiscard]] constexpr explicit operator bool() const noexcept { return active; }
};

/** Borrowed GPU timing service and frame slot for recording one command buffer. */
struct GpuTimingCommandContext {
	/** Borrowed GPU recorder that outlives this recording context. */
	class VulkanGpuTiming* timing = nullptr;
	/** Borrowed renderer frame slot; it must outlive command recording and zone scopes. */
	GpuTimingFrameSlot* frameSlot = nullptr;
};

/** Vulkan timestamp/query producer borrowing a neutral monitoring collector. */
class VulkanGpuTiming {
public:
	VulkanGpuTiming(DevGpuTiming& collector, uint64_t domainIdentity,
					uint64_t queueIdentity) noexcept;
	~VulkanGpuTiming();
	VulkanGpuTiming(const VulkanGpuTiming&) = delete;
	VulkanGpuTiming& operator=(const VulkanGpuTiming&) = delete;
	void initialize(const VulkanContext& vk) noexcept;
	/** Return whether the initialized Vulkan queue supports timestamp capture. */
	[[nodiscard]] bool supported() const noexcept;
	/** Return whether GPU capture is supported and enabled by the current timing configuration. */
	[[nodiscard]] bool enabled() const noexcept;

	/**
	 * Resolve queries only after the frame-slot submission has completed, append available records,
	 * and release the slot for reuse.
	 */
	void resolveCompleted(VulkanContext& vk, GpuTimingFrameSlot& slot) noexcept;
	/**
	 * Prepare a reusable frame slot for timestamps in commandBuffer. The Vulkan context, slot and
	 * command buffer must remain valid throughout recording and submission.
	 */
	[[nodiscard]] GpuTimingCommandContext
	beginFrameRecording(VulkanContext& vk, GpuTimingFrameSlot& slot, VkCommandBuffer commandBuffer,
						WindowFrameKey frame, AppTickId appTick) noexcept;
	/** Begin a single submission pair for an app-scoped transfer or readback. */
	[[nodiscard]] GpuTimingCommandContext beginIndependentRecording(
		VulkanContext& vk, VulkanIndependentGpuQueries& queries, VkCommandBuffer commandBuffer,
		AppTickId appTick, GpuTimingScope scope) noexcept;
	/**
	 * Finish outstanding timestamp scopes for this command recording and invalidate its borrowed
	 * context.
	 */
	void endFrameRecording(GpuTimingCommandContext& context,
						   VkCommandBuffer commandBuffer) noexcept;
	/** Mark the recorded timestamp plan under its accepted work receipt. */
	void markSubmitted(GpuTimingFrameSlot& slot,
					   const ::FlowUi::detail::renderer::WorkReport& report) noexcept;
	/** Discard unsubmitted timing plans and return the slot to the idle state. */
	void cancelRecording(GpuTimingFrameSlot& slot) noexcept;

	/**
	 * Write a beginning timestamp and return a frame-slot token, or an inactive token when capture
	 * is unavailable or full.
	 */
	[[nodiscard]] GpuTimingZoneToken beginZone(GpuTimingCommandContext* context,
											   VkCommandBuffer commandBuffer,
											   const TimingZoneDescriptor& descriptor,
											   TimingEntityRef entity = {}) noexcept;
	/** Write the ending timestamp for an active token in the same command context and command
	 * buffer. */
	void endZone(GpuTimingCommandContext* context, VkCommandBuffer commandBuffer,
				 GpuTimingZoneToken token) noexcept;

private:
	[[nodiscard]] GpuTimingCommandContext beginRecording(
		VulkanContext& vk, GpuTimingFrameSlot& slot, VkCommandBuffer commandBuffer,
		WindowFrameKey frame, AppTickId appTick, const TimingZoneDescriptor& descriptor,
		uint32_t queryCapacity) noexcept;
	[[nodiscard]] bool ensureQueryPool(VulkanContext& vk, GpuTimingFrameSlot& slot,
									   uint32_t desiredCapacity) noexcept;
	[[nodiscard]] GpuTimingZoneToken beginZoneUnchecked(GpuTimingFrameSlot& slot,
														VkCommandBuffer commandBuffer,
														const TimingZoneDescriptor& descriptor,
														TimingEntityRef entity) noexcept;

	GpuTimingProducerState& state_;
	const uint64_t domainIdentity_;
	const uint64_t queueIdentity_;
	std::atomic<uint64_t> nextCalibrationId_{1u};
	VkTimeDomainEXT hostTimeDomain_ = VK_TIME_DOMAIN_DEVICE_EXT;
};

/**
 * Lexical GPU timestamp pair for a command buffer. The command context and frame slot must remain
 * valid until destruction.
 */
class GpuCommandTimingZone {
public:
	/**
	 * Begin the scoped timing measurement when the recorder or context admits it; null pointers
	 * disable capture. Borrowed context and descriptor text must outlive the scope.
	 */
	GpuCommandTimingZone(GpuTimingCommandContext* context, VkCommandBuffer commandBuffer,
						 const TimingZoneDescriptor& descriptor,
						 TimingEntityRef entity = {}) noexcept;
	/** Write the ending timestamp for an admitted GPU zone. */
	~GpuCommandTimingZone() noexcept;

	/** Copying is disabled to preserve ownership and producer identity. */
	GpuCommandTimingZone(const GpuCommandTimingZone&) = delete;
	GpuCommandTimingZone& operator=(const GpuCommandTimingZone&) = delete;

private:
	GpuTimingCommandContext* context_ = nullptr;
	VkCommandBuffer commandBuffer_ = VK_NULL_HANDLE;
	GpuTimingZoneToken token_{};
};

} // namespace FlowUi::devSystems
#endif
