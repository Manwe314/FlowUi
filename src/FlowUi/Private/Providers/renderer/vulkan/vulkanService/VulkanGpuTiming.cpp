#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/VulkanGpuTiming.hpp"

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
#include "FlowUi/Private/Contracts/renderer/RendererWorkReports.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

#include "FlowUi/Private/Providers/renderer/vulkan/vulkanService/Vk_Context.hpp"
#include "devSystems/devMonitoringAndReporting/timing/DevTiming.hpp"

namespace FlowUi::devSystems {

namespace {

inline constexpr auto kTransferTiming = makeBuiltinTimingDescriptor(
	0xf0d64f3b1a7c2904ull, TimingCategory::Gpu, TimingZoneRole::GpuWork,
	CpuTimingLevel::OnlyFrameTime, "flowui.gpu.transfer_submission");
inline constexpr auto kReadbackTiming = makeBuiltinTimingDescriptor(
	0xf0d64f3b1a7c2905ull, TimingCategory::Gpu, TimingZoneRole::GpuWork,
	CpuTimingLevel::OnlyFrameTime, "flowui.gpu.readback_submission");

[[nodiscard]] uint64_t timestampMask(uint32_t validBits) noexcept {
	if (validBits >= 64u)
		return std::numeric_limits<uint64_t>::max();
	return (uint64_t{1u} << validBits) - 1u;
}

[[nodiscard]] uint64_t toNanoseconds(uint64_t ticks, double period) noexcept {
	const long double value = static_cast<long double>(ticks) * static_cast<long double>(period);
	if (!std::isfinite(value) ||
		value >= static_cast<long double>(std::numeric_limits<uint64_t>::max())) {
		return std::numeric_limits<uint64_t>::max();
	}
	return value > 0.0L ? static_cast<uint64_t>(value) : 0u;
}

struct GpuCalibrationSample {
	uint64_t id = 0u;
	uint64_t gpuTick = 0u;
	uint64_t cpuNs = 0u;
	uint64_t maximumDeviationNs = 0u;
	bool valid = false;
};

[[nodiscard]] uint64_t alignGpuTickToCpu(uint64_t gpuTick, const GpuCalibrationSample& calibration,
										 uint64_t mask, double timestampPeriodNs) noexcept {
	const uint64_t forward = (gpuTick - calibration.gpuTick) & mask;
	const uint64_t backward = (calibration.gpuTick - gpuTick) & mask;
	const long double tickDelta = forward <= backward ? static_cast<long double>(forward)
													  : -static_cast<long double>(backward);
	const long double aligned = static_cast<long double>(calibration.cpuNs) +
								tickDelta * static_cast<long double>(timestampPeriodNs);
	if (aligned <= 0.0L)
		return 0u;
	if (!std::isfinite(aligned) ||
		aligned >= static_cast<long double>(std::numeric_limits<uint64_t>::max())) {
		return std::numeric_limits<uint64_t>::max();
	}
	return static_cast<uint64_t>(aligned);
}

} // namespace

VulkanIndependentGpuQueries::~VulkanIndependentGpuQueries() noexcept {
	reset();
}

VulkanIndependentGpuQueries::VulkanIndependentGpuQueries(
	VulkanIndependentGpuQueries&& other) noexcept
	: slot(std::exchange(other.slot, {})), device(std::exchange(other.device, VK_NULL_HANDLE)) {}

VulkanIndependentGpuQueries& VulkanIndependentGpuQueries::operator=(
	VulkanIndependentGpuQueries&& other) noexcept {
	if (this != &other) {
		reset();
		slot = std::exchange(other.slot, {});
		device = std::exchange(other.device, VK_NULL_HANDLE);
	}
	return *this;
}

void VulkanIndependentGpuQueries::reset() noexcept {
	if (slot.queryPool != VK_NULL_HANDLE)
		vkDestroyQueryPool(device, slot.queryPool, nullptr);
	slot = {};
	device = VK_NULL_HANDLE;
}

VulkanGpuTiming::VulkanGpuTiming(DevGpuTiming& collector, uint64_t domainIdentity,
								 uint64_t queueIdentity) noexcept
	: state_(GpuTimingProviderAccess::state(collector)), domainIdentity_(domainIdentity),
	  queueIdentity_(queueIdentity) {}
VulkanGpuTiming::~VulkanGpuTiming() = default;

void VulkanGpuTiming::initialize(const VulkanContext& vk) noexcept {
	state_.supported_ = false;
	state_.timestampCommandsAvailable_ =
		vk.flags.has_flag(VulkanContext::Flag::synchronization2_enabled);
	state_.timestampValidBits_ = 0u;
	state_.timestampPeriodNs_ = 0.0;
	state_.calibratedTimestampsAvailable_ = false;
	hostTimeDomain_ = VK_TIME_DOMAIN_DEVICE_EXT;
	if (vk.phys == VK_NULL_HANDLE || vk.device == VK_NULL_HANDLE ||
		vk.graphicsQFamily == UINT32_MAX || !state_.timestampCommandsAvailable_)
		return;

	try {
		uint32_t familyCount = 0u;
		vkGetPhysicalDeviceQueueFamilyProperties(vk.phys, &familyCount, nullptr);
		if (vk.graphicsQFamily >= familyCount)
			return;
		std::vector<VkQueueFamilyProperties> families(familyCount);
		vkGetPhysicalDeviceQueueFamilyProperties(vk.phys, &familyCount, families.data());
		state_.timestampValidBits_ = families[vk.graphicsQFamily].timestampValidBits;
	} catch (...) {
		state_.queryPoolFailures_.fetch_add(1u, std::memory_order_relaxed);
		return;
	}
	if (state_.timestampValidBits_ == 0u)
		return;

	VkPhysicalDeviceProperties properties{};
	vkGetPhysicalDeviceProperties(vk.phys, &properties);
	state_.timestampPeriodNs_ = static_cast<double>(properties.limits.timestampPeriod);
	state_.supported_ = state_.timestampPeriodNs_ > 0.0;

	if (!state_.supported_ ||
		!vk.flags.has_flag(VulkanContext::Flag::calibrated_timestamps_enabled) ||
		!vk.getCalibratedTimestampsEXT)
		return;
	const auto getTimeDomains =
		reinterpret_cast<PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsEXT>(
			vkGetInstanceProcAddr(vk.instance, "vkGetPhysicalDeviceCalibrateableTimeDomainsEXT"));
	if (!getTimeDomains)
		return;
	try {
		uint32_t domainCount = 0u;
		const VkResult countResult = getTimeDomains(vk.phys, &domainCount, nullptr);
		vk.observeNativeResult(countResult, FlowUi::ErrorSite::VulkanDebugDiagnostic);
		if (countResult != VK_SUCCESS || domainCount == 0u)
			return;
		std::vector<VkTimeDomainEXT> domains(domainCount);
		const VkResult domainsResult = getTimeDomains(vk.phys, &domainCount, domains.data());
		vk.observeNativeResult(domainsResult, FlowUi::ErrorSite::VulkanDebugDiagnostic);
		if (domainsResult != VK_SUCCESS)
			return;
		const auto monotonic =
			std::find(domains.begin(), domains.end(), VK_TIME_DOMAIN_CLOCK_MONOTONIC_EXT);
		if (monotonic == domains.end())
			return;
		hostTimeDomain_ = *monotonic;
		state_.calibratedTimestampsAvailable_ = true;
	} catch (...) {
		// Device durations remain available on an explicitly uncalibrated lane.
	}
}

bool VulkanGpuTiming::supported() const noexcept {
	return state_.supported_;
}

bool VulkanGpuTiming::enabled() const noexcept {
	if (!state_.supported_ || !state_.timing_)
		return false;
	const auto config = state_.timing_->config();
	return config.gpuTimingEnabled &&
		(config.enabledCategoryMask & timingCategoryBit(TimingCategory::Gpu)) != 0u;
}

bool VulkanGpuTiming::ensureQueryPool(VulkanContext& vk, GpuTimingFrameSlot& slot,
									  uint32_t desiredCapacity) noexcept {
	if (slot.queryPool != VK_NULL_HANDLE && slot.queryCapacity == desiredCapacity)
		return true;
	if (slot.queryPool != VK_NULL_HANDLE) {
		vkDestroyQueryPool(vk.device, slot.queryPool, nullptr);
		slot.queryPool = VK_NULL_HANDLE;
	}

	VkQueryPoolCreateInfo createInfo{VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO};
	createInfo.queryType = VK_QUERY_TYPE_TIMESTAMP;
	createInfo.queryCount = desiredCapacity;
	const VkResult created = vkCreateQueryPool(vk.device, &createInfo, nullptr, &slot.queryPool);
	vk.observeNativeResult(created, FlowUi::ErrorSite::VulkanDebugDiagnostic);
	if (created != VK_SUCCESS) {
		state_.queryPoolFailures_.fetch_add(1u, std::memory_order_relaxed);
		slot.queryCapacity = 0u;
		return false;
	}
	slot.queryCapacity = desiredCapacity;
	try {
		slot.zones.reserve(desiredCapacity / 2u);
		slot.activeZones.reserve(desiredCapacity / 2u);
		slot.queryResults.resize(static_cast<size_t>(desiredCapacity) * 2u);
	} catch (...) {
		vkDestroyQueryPool(vk.device, slot.queryPool, nullptr);
		slot.queryPool = VK_NULL_HANDLE;
		slot.queryCapacity = 0u;
		state_.queryPoolFailures_.fetch_add(1u, std::memory_order_relaxed);
		return false;
	}
	return true;
}

void VulkanGpuTiming::resolveCompleted(VulkanContext& vk, GpuTimingFrameSlot& slot) noexcept {
	if (!slot.submitted)
		return;
	slot.submitted = false;
	if (slot.queryPool == VK_NULL_HANDLE || slot.usedQueries == 0u || slot.zones.empty())
		return;

	const VkResult result = vkGetQueryPoolResults(
		vk.device, slot.queryPool, 0u, slot.usedQueries,
		static_cast<size_t>(slot.usedQueries) * 2u * sizeof(uint64_t), slot.queryResults.data(),
		2u * sizeof(uint64_t), VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT);
	vk.observeNativeResult(result, FlowUi::ErrorSite::VulkanDebugDiagnostic);
	if (result != VK_SUCCESS) {
		state_.queryReadFailures_.fetch_add(1u, std::memory_order_relaxed);
		return;
	}

	try {
		const uint64_t mask = timestampMask(state_.timestampValidBits_);
		GpuCalibrationSample calibration{};
		if (state_.calibratedTimestampsAvailable_ && vk.getCalibratedTimestampsEXT) {
			const VkCalibratedTimestampInfoEXT timestampInfos[2] = {
				{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT, nullptr,
				 VK_TIME_DOMAIN_DEVICE_EXT},
				{VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_EXT, nullptr, hostTimeDomain_},
			};
			uint64_t timestamps[2]{};
			uint64_t maximumDeviation = 0u;
			const uint64_t cpuBefore = state_.timing_->nowNs();
			const VkResult calibrationResult = vk.getCalibratedTimestampsEXT(
				vk.device, 2u, timestampInfos, timestamps, &maximumDeviation);
			vk.observeNativeResult(calibrationResult, FlowUi::ErrorSite::VulkanDebugDiagnostic);
			const uint64_t cpuAfter = state_.timing_->nowNs();
			if (calibrationResult == VK_SUCCESS) {
				calibration.id = nextCalibrationId_.fetch_add(1u, std::memory_order_relaxed);
				if (calibration.id == 0u) {
					calibration.id = nextCalibrationId_.fetch_add(1u, std::memory_order_relaxed);
				}
				calibration.gpuTick = timestamps[0] & mask;
				const uint64_t callSpan = cpuAfter - cpuBefore;
				calibration.cpuNs = cpuBefore + callSpan / 2u;
				calibration.maximumDeviationNs =
					maximumDeviation > std::numeric_limits<uint64_t>::max() - callSpan
						? std::numeric_limits<uint64_t>::max()
						: maximumDeviation + callSpan;
				calibration.valid = true;
			}
		}
		std::vector<GpuTimingRecord> resolved;
		resolved.reserve(slot.zones.size());
		for (uint32_t zoneIndex = 0u; zoneIndex < slot.zones.size(); ++zoneIndex) {
			const GpuTimingZonePlan& zone = slot.zones[zoneIndex];
			if (!zone.ended)
				continue;
			const size_t beginOffset = static_cast<size_t>(zone.beginQuery) * 2u;
			const size_t endOffset = static_cast<size_t>(zone.endQuery) * 2u;
			if (slot.queryResults[beginOffset + 1u] == 0u ||
				slot.queryResults[endOffset + 1u] == 0u) {
				state_.unavailableQueries_.fetch_add(1u, std::memory_order_relaxed);
				continue;
			}
			const uint64_t begin = slot.queryResults[beginOffset] & mask;
			const uint64_t end = slot.queryResults[endOffset] & mask;
			const uint64_t duration = (end - begin) & mask;
			uint16_t flags = gpuTimingRecordFlags(GpuTimingRecordFlag::Completed);
			if (!calibration.valid)
				flags |= gpuTimingRecordFlags(GpuTimingRecordFlag::Uncalibrated);
			if (slot.detailTruncated)
				flags |= gpuTimingRecordFlags(GpuTimingRecordFlag::DetailTruncated);
			resolved.push_back(GpuTimingRecord{
				.startTick = begin,
				.durationTicks = duration,
				.durationNs = toNanoseconds(duration, state_.timestampPeriodNs_),
				.timestamp_period_ns = state_.timestampPeriodNs_,
				.timestamp_valid_bits = state_.timestampValidBits_,
				.cpuAlignedStartNs =
					calibration.valid
						? alignGpuTickToCpu(begin, calibration, mask, state_.timestampPeriodNs_)
						: 0u,
				.calibrationMaximumDeviationNs = calibration.maximumDeviationNs,
				.submissionSerial = slot.submissionSerial,
				.device_identity = slot.device_identity,
				.queue_identity = slot.queue_identity,
				.typeId = zone.typeId,
				.frame = slot.frame,
				.appTick = slot.appTick,
				.primaryEntityId = zone.entity.primaryId,
				.secondaryEntityId = zone.entity.secondaryId,
				.calibrationId = calibration.id,
				.zone_index = zoneIndex,
				.parentZoneIndex = zone.parentZoneIndex,
				.queueFamilyIndex = slot.queueFamilyIndex,
				.beginStage = zone.beginStage == VK_PIPELINE_STAGE_2_TOP_OF_PIPE_BIT
								  ? GpuTimingStage::CommandStart
								  : GpuTimingStage::Unknown,
				.endStage = zone.endStage == VK_PIPELINE_STAGE_2_BOTTOM_OF_PIPE_BIT
								? GpuTimingStage::CommandEnd
								: GpuTimingStage::Unknown,
				.entityKind = zone.entity.kind,
				.depth = zone.depth,
				.flags = flags,
					.window = slot.window,
					.deviceEpoch = slot.deviceEpoch,
					.targetGeneration = slot.targetGeneration,
					.frameEpoch = slot.frameEpoch,
					.attemptIdentity = slot.attemptIdentity,
					.completionLane = slot.completionLane,
					.scope = slot.scope,
			});
		}

		state_.resolvedSubmissions_.fetch_add(1u, std::memory_order_relaxed);
		state_.recordedZones_.fetch_add(resolved.size(), std::memory_order_relaxed);
		const size_t recordCapacity = state_.timing_->config().producerRecordCapacity;
		std::lock_guard lock(state_.recordsMutex_);
		const size_t available =
			recordCapacity - std::min(state_.completedRecords_.size(), recordCapacity);
		const size_t retained = std::min(resolved.size(), available);
		state_.completedRecords_.insert(state_.completedRecords_.end(),
										std::make_move_iterator(resolved.begin()),
										std::make_move_iterator(resolved.begin() + retained));
		if (retained != resolved.size()) {
			state_.droppedRecords_.fetch_add(resolved.size() - retained, std::memory_order_relaxed);
		}
	} catch (...) {
		state_.droppedRecords_.fetch_add(slot.zones.size(), std::memory_order_relaxed);
	}
}

GpuTimingCommandContext VulkanGpuTiming::beginFrameRecording(VulkanContext& vk,
															 GpuTimingFrameSlot& slot,
															 VkCommandBuffer commandBuffer,
															 WindowFrameKey frame,
															 AppTickId appTick) noexcept {
	return beginRecording(vk, slot, commandBuffer, frame, appTick, gpu_timing_zones::kSubmission,
						  state_.timing_->config().gpuQueryCapacityPerFrame);
}

GpuTimingCommandContext VulkanGpuTiming::beginIndependentRecording(
	VulkanContext& vk, VulkanIndependentGpuQueries& queries, VkCommandBuffer commandBuffer,
	AppTickId appTick, GpuTimingScope scope) noexcept {
	if (appTick == 0u)
		return {};
	queries.device = vk.device;
	const auto& descriptor = scope == GpuTimingScope::Transfer ? kTransferTiming : kReadbackTiming;
	return beginRecording(vk, queries.slot, commandBuffer, {}, appTick, descriptor, 2u);
}

GpuTimingCommandContext VulkanGpuTiming::beginRecording(
	VulkanContext& vk, GpuTimingFrameSlot& slot, VkCommandBuffer commandBuffer, WindowFrameKey frame,
	AppTickId appTick, const TimingZoneDescriptor& descriptor, uint32_t queryCapacity) noexcept {
	cancelRecording(slot);
	const bool recordingEnabled = enabled();
	if (!recordingEnabled || commandBuffer == VK_NULL_HANDLE) {
		if (!recordingEnabled && slot.queryPool != VK_NULL_HANDLE) {
			vkDestroyQueryPool(vk.device, slot.queryPool, nullptr);
			slot.queryPool = VK_NULL_HANDLE;
			slot.queryCapacity = 0u;
		}
		return {};
	}
	if (!ensureQueryPool(vk, slot, queryCapacity))
		return {};

	slot.frame = frame;
	slot.appTick = appTick;
	slot.submissionSerial = 0u;
	slot.queueFamilyIndex = vk.graphicsQFamily;
	slot.device_identity = domainIdentity_;
	slot.queue_identity = queueIdentity_;
	slot.usedQueries = 0u;
	slot.zones.clear();
	slot.activeZones.clear();
	slot.detailTruncated = false;
	slot.recording = true;
	vkCmdResetQueryPool(commandBuffer, slot.queryPool, 0u, slot.queryCapacity);
	GpuTimingCommandContext context{this, &slot};
	(void)beginZoneUnchecked(slot, commandBuffer, descriptor, {});
	return context;
}

void VulkanGpuTiming::endFrameRecording(GpuTimingCommandContext& context,
										VkCommandBuffer commandBuffer) noexcept {
	if (context.timing != this || !context.frameSlot || !context.frameSlot->recording)
		return;
	GpuTimingFrameSlot& slot = *context.frameSlot;
	while (slot.activeZones.size() > 1u) {
		endZone(&context, commandBuffer, GpuTimingZoneToken{slot.activeZones.back(), true});
	}
	if (!slot.activeZones.empty()) {
		endZone(&context, commandBuffer, GpuTimingZoneToken{slot.activeZones.back(), true});
	}
	slot.recording = false;
	context = {};
}

void VulkanGpuTiming::markSubmitted(GpuTimingFrameSlot& slot,
									 const ::FlowUi::detail::renderer::WorkReport& report) noexcept {
	if (slot.queryPool == VK_NULL_HANDLE || slot.zones.empty())
		return;
	slot.submissionSerial = report.receipt.serial;
	slot.queue_identity = static_cast<uint64_t>(report.receipt.completionLane) + 1u;
	slot.deviceEpoch = report.deviceEpoch;
	slot.targetGeneration = report.targetGeneration;
	slot.frameEpoch = report.frameEpoch;
	slot.attemptIdentity = report.attemptIdentity;
	slot.window = report.window;
	slot.completionLane = report.receipt.completionLane;
	using ::FlowUi::detail::renderer::WorkOperation;
	switch (report.operation) {
		case WorkOperation::ViewportJob: slot.scope = GpuTimingScope::ViewportJob; break;
		case WorkOperation::Transfer: slot.scope = GpuTimingScope::Transfer; break;
		case WorkOperation::Observation: slot.scope = GpuTimingScope::Readback; break;
		default: slot.scope = GpuTimingScope::WindowFrame; break;
	}
	slot.submitted = true;
}

void VulkanGpuTiming::cancelRecording(GpuTimingFrameSlot& slot) noexcept {
	slot.recording = false;
	slot.submitted = false;
	slot.usedQueries = 0u;
	slot.zones.clear();
	slot.activeZones.clear();
	slot.detailTruncated = false;
}

GpuTimingZoneToken VulkanGpuTiming::beginZone(GpuTimingCommandContext* context,
											  VkCommandBuffer commandBuffer,
											  const TimingZoneDescriptor& descriptor,
											  TimingEntityRef entity) noexcept {
	if (!context || context->timing != this || !context->frameSlot)
		return {};
	return beginZoneUnchecked(*context->frameSlot, commandBuffer, descriptor, entity);
}

GpuTimingZoneToken VulkanGpuTiming::beginZoneUnchecked(GpuTimingFrameSlot& slot,
													   VkCommandBuffer commandBuffer,
													   const TimingZoneDescriptor& descriptor,
													   TimingEntityRef entity) noexcept {
	if (!slot.recording || commandBuffer == VK_NULL_HANDLE || slot.queryPool == VK_NULL_HANDLE)
		return {};
	if (slot.usedQueries + 2u > slot.queryCapacity) {
		if (!slot.detailTruncated)
			state_.truncatedZones_.fetch_add(1u, std::memory_order_relaxed);
		slot.detailTruncated = true;
		return {};
	}
	const uint32_t planIndex = static_cast<uint32_t>(slot.zones.size());
	const uint32_t beginQuery = slot.usedQueries++;
	const uint32_t endQuery = slot.usedQueries++;
	slot.zones.push_back(GpuTimingZonePlan{
		.entity = entity,
		.typeId = descriptor.typeId,
		.beginQuery = beginQuery,
		.endQuery = endQuery,
		.parentZoneIndex = slot.activeZones.empty() ? UINT32_MAX : slot.activeZones.back(),
		.depth = static_cast<uint8_t>(std::min<size_t>(slot.activeZones.size(), UINT8_MAX)),
	});
	slot.activeZones.push_back(planIndex);
	vkCmdWriteTimestamp2(commandBuffer, slot.zones.back().beginStage, slot.queryPool, beginQuery);
	return GpuTimingZoneToken{planIndex, true};
}

void VulkanGpuTiming::endZone(GpuTimingCommandContext* context, VkCommandBuffer commandBuffer,
							  GpuTimingZoneToken token) noexcept {
	if (!token || !context || context->timing != this || !context->frameSlot ||
		commandBuffer == VK_NULL_HANDLE)
		return;
	GpuTimingFrameSlot& slot = *context->frameSlot;
	if (!slot.recording || slot.activeZones.empty() || slot.activeZones.back() != token.planIndex ||
		token.planIndex >= slot.zones.size())
		return;
	GpuTimingZonePlan& plan = slot.zones[token.planIndex];
	vkCmdWriteTimestamp2(commandBuffer, plan.endStage, slot.queryPool, plan.endQuery);
	plan.ended = true;
	slot.activeZones.pop_back();
}

GpuCommandTimingZone::GpuCommandTimingZone(GpuTimingCommandContext* context,
										   VkCommandBuffer commandBuffer,
										   const TimingZoneDescriptor& descriptor,
										   TimingEntityRef entity) noexcept
	: context_(context), commandBuffer_(commandBuffer) {
	if (context_ && context_->timing) {
		token_ = context_->timing->beginZone(context_, commandBuffer_, descriptor, entity);
	}
}

GpuCommandTimingZone::~GpuCommandTimingZone() noexcept {
	if (context_ && context_->timing)
		context_->timing->endZone(context_, commandBuffer_, token_);
}

} // namespace FlowUi::devSystems

#endif
