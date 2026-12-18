#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <cstdint>
#include <memory>
#include <string_view>
#include <vector>

#include "devSystems/devMonitoringAndReporting/timing/DevTimingTypes.hpp"

namespace FlowUi::devSystems {

class CpuTimingZone;
class ManualTimingZone;
class DevTiming;
class DevGpuTiming;

/**
 * @brief Choose how a recorder handles an unseen descriptor identity.
 * Descriptor strings are borrowed and must outlive the timing owner under either policy.
 */
enum class TimingDescriptorPolicy : uint8_t {
	RegisterOnUse, /**< Try to cache and register metadata on first use. This may allocate. */
	PreparedOnly /**< Drop the zone if this recorder lacks the ID. Call prepareDescriptor() first. */
};

/**
 * @brief Records CPU timing on one attached thread.
 *
 * Use the recorder on its attached thread. Keep DevTiming alive until all zones and attachments
 * have been destroyed.
 */
class DevTimingRecorder {
public:
	/** @brief Release owned monitoring state after dependent recorders, attachments and scopes are finished. */
	~DevTimingRecorder();

	/** Copying is disabled to preserve ownership and producer identity. */
	DevTimingRecorder(const DevTimingRecorder&) = delete;
	/** Copy assignment would overwrite an attached recorder. */
	DevTimingRecorder& operator=(const DevTimingRecorder&) = delete;
	/** Moving is disabled to preserve the owner and active scope addresses. */
	DevTimingRecorder(DevTimingRecorder&&) = delete;
	/** Move assignment would invalidate active zone references. */
	DevTimingRecorder& operator=(DevTimingRecorder&&) = delete;

	/**
	 * @brief Attempt to open a CPU zone on the attached producer thread.
	 *
	 * Keep descriptor strings alive for the lifetime of the timing service. TimingDescriptorPolicy
	 * controls first-use registration.
	 * @return An inactive token when filtering, stack capacity or descriptor policy prevents
	 * admission.
	 */
	[[nodiscard]] ActiveZoneToken tryBegin(
		const TimingZoneDescriptor& descriptor,
		TimingEntityRef entity = {},
		TimingDescriptorPolicy policy = TimingDescriptorPolicy::RegisterOnUse) noexcept;
	/**
	 * @brief Cache metadata on this recorder before entering an allocation-free path.
	 * A failed insertion can leave the descriptor unavailable. Keep the descriptor strings alive
	 * for the lifetime of the timing owner.
	 */
	void prepareDescriptor(const TimingZoneDescriptor& descriptor) noexcept;
	/** @brief End the admitted zone with the supplied completion flags; inactive tokens are ignored. */
	void end(
		ActiveZoneToken token,
		TimingRecordFlag result = TimingRecordFlag::Completed) noexcept;
	/** @brief End a CPU zone and add its inclusive duration to the supplied element definition aggregate. */
	void endElement(
		ActiveZoneToken token,
		FlowDefinitionID definition,
		TimingRecordFlag result = TimingRecordFlag::Completed) noexcept;

	/**
	 * @brief Set the window frame and application tick copied into subsequently opened zones on this
	 * producer.
	 */
	void setFrameContext(WindowFrameKey frame, AppTickId appTick = 0u) noexcept;
	/** @brief Read the app-tick context on this recorder's producer thread. */
	[[nodiscard]] AppTickId currentAppTick() const noexcept;
	/** @brief Clear window-frame attribution for subsequent producer records. */
	void clearFrameContext() noexcept;

	/** @brief Count active published scopes in the half-open [first_tick, end_tick) tick interval. */
	[[nodiscard]] uint64_t pending_scope_count(AppTickId first_tick,
											   AppTickId end_tick) const noexcept;
	/** @brief Return this producer track identity. */
	[[nodiscard]] TimingTrackId trackId() const noexcept;
	/** @brief Borrow this producer track name; the owner retains its storage. */
	[[nodiscard]] std::string_view trackName() const noexcept;

private:
	friend class DevTiming;
	friend class DevTimingThreadAttachment;

	struct Impl;
	explicit DevTimingRecorder(
		DevTiming& owner,
		TimingTrackId track,
		std::string_view trackName,
		uint32_t recordCapacity);
	void detachCurrentThread() noexcept;
	void drainInto(std::vector<CpuTimingRecord>& output);
	void drainElementAggregatesInto(std::vector<ElementDefinitionTimingAggregate>& output);
	[[nodiscard]] TimingQualitySnapshot qualitySnapshot() const noexcept;

	std::unique_ptr<Impl> impl_{};
};

/**
 * @brief Move-only lease attaching one CPU timing recorder to the current thread.
 *
 * Destroy the attachment on that thread before destroying the DevTiming owner.
 */
class DevTimingThreadAttachment {
public:
	/** Construct an empty inactive handle. */
	DevTimingThreadAttachment() noexcept = default;
	/** @brief Detach the current thread recorder; its monitoring owner must still be alive. */
	~DevTimingThreadAttachment();

	/** Copying is disabled to preserve ownership and producer identity. */
	DevTimingThreadAttachment(const DevTimingThreadAttachment&) = delete;
	/** A thread attachment cannot be shared by copy. */
	DevTimingThreadAttachment& operator=(const DevTimingThreadAttachment&) = delete;
	/**
	 * @brief Transfer ownership of the thread attachment from other; the moved-from attachment becomes
	 * empty.
	 */
	DevTimingThreadAttachment(DevTimingThreadAttachment&& other) noexcept;
	/** @brief Detach this lease, then take other's recorder; other becomes empty. */
	DevTimingThreadAttachment& operator=(DevTimingThreadAttachment&& other) noexcept;

	/** @brief True while this lease holds a recorder. A default or moved-from lease is empty. */
	[[nodiscard]] explicit operator bool() const noexcept { return recorder_ != nullptr; }
	/**
	 * @brief Borrow the attached producer. The attachment must be nonempty and its monitoring owner must
	 * still exist.
	 */
	[[nodiscard]] DevTimingRecorder& recorder() const noexcept { return *recorder_; }

private:
	friend class DevTiming;
	explicit DevTimingThreadAttachment(DevTimingRecorder& recorder) noexcept
		: recorder_(&recorder) {}
	void reset() noexcept;

	DevTimingRecorder* recorder_ = nullptr;
};

/**
 * @brief Owns per-thread timing producers, descriptor metadata and capture settings.
 *
 * Attach each producing thread before opening timing zones. Registered descriptor strings must
 * outlive the timing service.
 */
class DevTiming {
public:
	/**
	 * @brief Create a timing service with the requested collection policy and recorder capacities.
	 */
	explicit DevTiming(DevTimingConfig config = {});
	/** @brief Release owned monitoring state after dependent recorders, attachments and scopes are finished. */
	~DevTiming();

	/** Copying is disabled to preserve ownership and producer identity. */
	DevTiming(const DevTiming&) = delete;
	/** Copy assignment would replace registered tracks and recorders. */
	DevTiming& operator=(const DevTiming&) = delete;
	/** Moving is disabled to preserve the owner and active scope addresses. */
	DevTiming(DevTiming&&) = delete;
	/** Move assignment would invalidate recorder references to their owner. */
	DevTiming& operator=(DevTiming&&) = delete;

	/**
	 * @brief Attach a producer to the calling thread, copying the track name.
	 * @return A lease that must be destroyed on the same thread before the timing owner.
	 */
	[[nodiscard]] DevTimingThreadAttachment attachCurrentThread(std::string_view trackName);
	/** @brief Append newly completed records to destination and consume them from producer queues. */
	void drain_completed_records_into(std::vector<CpuTimingRecord>& destination);
	/** @brief Consume newly completed producer records into a new owned vector. */
	[[nodiscard]] std::vector<CpuTimingRecord> drainCompletedRecords();
	/** @brief Drain and merge element aggregates into reusable caller storage. */
	void drain_element_aggregates_into(std::vector<ElementDefinitionTimingAggregate>& destination);
	/** @brief Consume newly completed per-definition aggregates into a new owned vector. */
	[[nodiscard]] std::vector<ElementDefinitionTimingAggregate> drainElementTimingAggregates();
	/** @brief Registration revision used to avoid repeated metadata copies. */
	[[nodiscard]] uint64_t metadata_revision() const noexcept;
	/**
	 * @brief Copy registered timing descriptor metadata. Descriptor string views remain borrowed from their
	 * original static storage.
	 */
	[[nodiscard]] std::vector<TimingZoneDescriptor> descriptorSnapshot() const;
	/** @brief Copy registered CPU producer track metadata into owned strings. */
	[[nodiscard]] std::vector<TimingTrackDescriptor> trackSnapshot() const;
	/** @brief Return cumulative capture capability and quality counters without consuming records. */
	[[nodiscard]] TimingQualitySnapshot qualitySnapshot() const;

	/**
	 * @brief Apply monitoring or reporting configuration; retained storage and pending work follow the
	 * owning service policy.
	 */
	void setConfig(const DevTimingConfig& config) noexcept;
	/** @brief Return a copy of the current effective configuration. */
	[[nodiscard]] DevTimingConfig config() const noexcept;
	/** @brief Borrow CPU clock-read overhead calibration for the lifetime of the timing owner. */
	[[nodiscard]] const TimingClockCalibration& clockCalibration() const noexcept;

	/** @brief Count worker scopes in the half-open [first_tick, end_tick) tick interval. */
	[[nodiscard]] uint64_t pending_scope_count(AppTickId first_tick,
											   AppTickId end_tick) const noexcept;
	/** @brief Read the monotonic capture clock used by CPU zones and tick boundaries. */
	[[nodiscard]] uint64_t nowNs() const noexcept;

private:
	friend class DevTimingRecorder;
	friend class DevGpuTiming;
	struct Impl;

	[[nodiscard]] uint64_t configGeneration() const noexcept;
	[[nodiscard]] DevTimingConfig recorderConfig(uint64_t& generation) const noexcept;
	void registerDescriptor(const TimingZoneDescriptor& descriptor) noexcept;

	std::unique_ptr<Impl> impl_{};
};

/** @brief Borrow the recorder itself or the recorder held by a nonempty thread attachment. */
[[nodiscard]] inline DevTimingRecorder& timingRecorder(DevTimingRecorder& recorder) noexcept {
	return recorder;
}

/** @brief Borrow the recorder itself or the recorder held by a nonempty thread attachment. */
[[nodiscard]] inline DevTimingRecorder& timingRecorder(
	DevTimingThreadAttachment& attachment) noexcept {
	return attachment.recorder();
}

} // namespace FlowUi::devSystems

#endif
