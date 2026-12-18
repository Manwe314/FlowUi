#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2

#include <chrono>

#include "devSystems/devMonitoringAndReporting/memory/DevMemoryRecorder.hpp"

namespace FlowUi::devSystems {

/**
 * @brief Record acquisition and release of external bytes without owning the buffer.
 *
 * Move construction transfers the sole responsibility for recording release. Keep the recorder
 * alive until the last active scope ends.
 */
class DevExternalMemoryScope {
public:
	/**
	 * @brief Record acquisition of bytes from source when recorder is present; recorder is borrowed and must
	 * outlive the scope.
	 */
	DevExternalMemoryScope(
		DevMemoryRecorder* recorder,
		MemorySourceId source,
		uint64_t bytes,
		MemoryLifetimeId lifetime = 0u) noexcept;
	/** @brief Record release of the tracked external bytes without freeing their actual storage. */
	~DevExternalMemoryScope() noexcept;

	/** Each acquisition has a single release recorder. */
	DevExternalMemoryScope(const DevExternalMemoryScope&) = delete;
	/** Copy assignment would duplicate release responsibility. */
	DevExternalMemoryScope& operator=(const DevExternalMemoryScope&) = delete;
	/** @brief Transfer release-recording responsibility; the moved-from scope becomes inactive. */
	DevExternalMemoryScope(DevExternalMemoryScope&& other) noexcept;
	/** Only move construction can transfer responsibility for recording release. */
	DevExternalMemoryScope& operator=(DevExternalMemoryScope&&) = delete;

private:
	DevMemoryRecorder* recorder_ = nullptr;
	MemorySourceId source_ = 0u;
	MemoryLifetimeId lifetime_ = 0u;
	uint64_t bytes_ = 0u;
};

} // namespace FlowUi::devSystems

#endif
