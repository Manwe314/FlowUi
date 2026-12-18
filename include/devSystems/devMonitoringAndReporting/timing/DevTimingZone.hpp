#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include "devSystems/devMonitoringAndReporting/timing/DevTiming.hpp"

namespace FlowUi::devSystems {

/**
 * @brief Close the admitted CPU measurement automatically at scope exit.
 *
 * This scope cannot move. Descriptor text must outlive the timing service.
 */
class CpuTimingZone {
public:
	/**
	 * @brief Try to begin a zone using the chosen descriptor registration policy.
	 * The recorder must outlive the scope. Descriptor text must outlive the timing service.
	 */
	CpuTimingZone(
		DevTimingRecorder& recorder,
		const TimingZoneDescriptor& descriptor,
		TimingEntityRef entity = {},
		TimingDescriptorPolicy policy = TimingDescriptorPolicy::RegisterOnUse) noexcept;
	/**
	 * @brief Try to begin a zone with registration on first use. A null recorder disables capture.
	 * The recorder must outlive the scope. Descriptor text must outlive the timing service.
	 */
	CpuTimingZone(
		DevTimingRecorder* recorder,
		const TimingZoneDescriptor& descriptor,
		TimingEntityRef entity = {}) noexcept;
	/** @brief End the admitted CPU zone as completed. */
	~CpuTimingZone() noexcept;

	/** Copying is disabled to preserve ownership and producer identity. */
	CpuTimingZone(const CpuTimingZone&) = delete;
	/** Only the original scope can close this measurement. */
	CpuTimingZone& operator=(const CpuTimingZone&) = delete;
	/** Moving is disabled to preserve the owner and active scope addresses. */
	CpuTimingZone(CpuTimingZone&&) = delete;
	/** Move assignment cannot transfer a lexical measurement. */
	CpuTimingZone& operator=(CpuTimingZone&&) = delete;

private:
	DevTimingRecorder* recorder_ = nullptr;
	ActiveZoneToken token_{};
};

/**
 * @brief Move-only CPU measurement with explicit begin and end operations.
 *
 * Destruction marks a still-active zone incomplete. Descriptor text must outlive the timing
 * service.
 */
class ManualTimingZone {
public:
	/** Construct an empty inactive handle. */
	ManualTimingZone() noexcept = default;
	/**
	 * @brief Try to begin a manual zone with the specified registration policy.
	 * Keep the recorder alive through the zone and its descriptor text through timing service
	 * destruction.
	 */
	ManualTimingZone(
		DevTimingRecorder& recorder,
		const TimingZoneDescriptor& descriptor,
		TimingEntityRef entity = {},
		TimingDescriptorPolicy policy = TimingDescriptorPolicy::RegisterOnUse) noexcept;
	/** @brief End any still-active zone as incomplete. */
	~ManualTimingZone() noexcept;

	/** Copying is disabled to preserve ownership and producer identity. */
	ManualTimingZone(const ManualTimingZone&) = delete;
	/** Transfer an active zone by move to preserve a single end operation. */
	ManualTimingZone& operator=(const ManualTimingZone&) = delete;
	/** @brief Transfer the active measurement and leave the source inactive. */
	ManualTimingZone(ManualTimingZone&& other) noexcept;
	/** @brief Mark this scope incomplete, then transfer other's active zone; other becomes empty. */
	ManualTimingZone& operator=(ManualTimingZone&& other) noexcept;

	/**
	 * @brief Mark an active zone incomplete and try to begin another.
	 * Use the recorder on its attached thread. Keep it alive until the zone closes and keep
	 * descriptor text alive for the lifetime of the timing service.
	 */
	void begin(
		DevTimingRecorder& recorder,
		const TimingZoneDescriptor& descriptor,
		TimingEntityRef entity = {}) noexcept;
	/** @brief End the admitted zone with the supplied completion flags; inactive tokens are ignored. */
	void end(TimingRecordFlag result = TimingRecordFlag::Completed) noexcept;
	/** @brief Return whether this manual timing scope currently owns an admitted zone. */
	[[nodiscard]] bool active() const noexcept { return static_cast<bool>(token_); }

private:
	void abandon() noexcept;

	DevTimingRecorder* recorder_ = nullptr;
	ActiveZoneToken token_{};
};

/**
 * @brief Time an element invocation and contribute its duration to per-definition totals.
 *
 * A null recorder disables capture.
 */
class ElementTimingZone {
public:
	/**
	 * @brief Measure an invocation for this definition and instance.
	 * A null recorder disables capture. A supplied recorder must outlive the scope.
	 */
	ElementTimingZone(
		DevTimingRecorder* recorder,
		FlowDefinitionID definition,
		FlowElementID instance) noexcept;
	/** @brief End any still-active zone as incomplete. */
	~ElementTimingZone() noexcept;

	/** Copying is disabled to preserve ownership and producer identity. */
	ElementTimingZone(const ElementTimingZone&) = delete;
	/** Only one scope can contribute the element’s measured duration. */
	ElementTimingZone& operator=(const ElementTimingZone&) = delete;

	/** @brief End the admitted zone with the supplied completion flags; inactive tokens are ignored. */
	void end(TimingRecordFlag result = TimingRecordFlag::Completed) noexcept;

private:
	DevTimingRecorder* recorder_ = nullptr;
	FlowDefinitionID definition_{};
	ActiveZoneToken token_{};
};


} // namespace FlowUi::devSystems

#define FLOWUI_DEV_TIMING_JOIN_IMPL(left, right) left##right
#define FLOWUI_DEV_TIMING_JOIN(left, right) FLOWUI_DEV_TIMING_JOIN_IMPL(left, right)

#define FLOWUI_DEV_TIMING_ZONE_LEVEL_IMPL(                                      \
	recorder, category, role, level, name, entity, unique)                       \
	static constexpr auto FLOWUI_DEV_TIMING_JOIN(_flowTimingDescriptor_, unique) = \
		::FlowUi::devSystems::makeTimingDescriptor(                               \
			category, role, name,                                                   \
			::FlowUi::devSystems::TimingSourceLocation::current(), level);          \
	[[maybe_unused]] ::FlowUi::devSystems::CpuTimingZone                         \
		FLOWUI_DEV_TIMING_JOIN(_flowTimingZone_, unique){                        \
			::FlowUi::devSystems::timingRecorder(recorder),                        \
			FLOWUI_DEV_TIMING_JOIN(_flowTimingDescriptor_, unique),                \
			entity}

#define FLOWUI_DEV_TIMING_ZONE_POINTER_LEVEL_IMPL(                              \
	recorder, category, role, level, name, entity, unique)                       \
	static constexpr auto FLOWUI_DEV_TIMING_JOIN(_flowTimingDescriptor_, unique) = \
		::FlowUi::devSystems::makeTimingDescriptor(                               \
			category, role, name,                                                   \
			::FlowUi::devSystems::TimingSourceLocation::current(), level);          \
	[[maybe_unused]] ::FlowUi::devSystems::CpuTimingZone                         \
		FLOWUI_DEV_TIMING_JOIN(_flowTimingZone_, unique){                        \
			recorder, FLOWUI_DEV_TIMING_JOIN(_flowTimingDescriptor_, unique), entity}

#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 1
/**
 * Open a lexical summary-level CPU zone on a recorder or valid thread attachment. The name
 * must be compile-time text whose storage outlives registration. Disabled build levels do not
 * evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE(recorder, category, role, name)                  \
	FLOWUI_DEV_TIMING_ZONE_LEVEL_IMPL(                                            \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Summary,   \
		name, ::FlowUi::devSystems::TimingEntityRef{}, __COUNTER__)

/**
 * Open a summary-level CPU zone attributed to the supplied TimingEntityRef. Disabled build
 * levels do not evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE_ENTITY(recorder, category, role, name, entity)   \
	FLOWUI_DEV_TIMING_ZONE_LEVEL_IMPL(                                            \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Summary,   \
		name, entity, __COUNTER__)
/**
 * Open a summary-level CPU zone when the recorder pointer is nonnull. Disabled build levels
 * do not evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE_IF(recorder, category, role, name)               \
	FLOWUI_DEV_TIMING_ZONE_POINTER_LEVEL_IMPL(                                    \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Summary,   \
		name, ::FlowUi::devSystems::TimingEntityRef{}, __COUNTER__)
#else
#define FLOWUI_DEV_TIMING_ZONE(recorder, category, role, name) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_ENTITY(recorder, category, role, name, entity) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_IF(recorder, category, role, name) ((void)0)
#endif

#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
/**
 * Open a lexical balanced-level CPU zone when that detail is compiled and enabled. Disabled
 * build levels do not evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE_BALANCED(recorder, category, role, name)         \
	FLOWUI_DEV_TIMING_ZONE_LEVEL_IMPL(                                            \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Balanced,    \
		name, ::FlowUi::devSystems::TimingEntityRef{}, __COUNTER__)
/**
 * Open a balanced-level CPU zone attributed to the supplied TimingEntityRef. Disabled build
 * levels do not evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE_BALANCED_ENTITY(recorder, category, role, name, entity) \
	FLOWUI_DEV_TIMING_ZONE_LEVEL_IMPL(                                            \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Balanced,    \
		name, entity, __COUNTER__)
/**
 * Open a balanced-level CPU zone when the recorder pointer is nonnull. Disabled build levels
 * do not evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(recorder, category, role, name)      \
	FLOWUI_DEV_TIMING_ZONE_POINTER_LEVEL_IMPL(                                    \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Balanced,  \
		name, ::FlowUi::devSystems::TimingEntityRef{}, __COUNTER__)
#else
#define FLOWUI_DEV_TIMING_ZONE_BALANCED(recorder, category, role, name) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_BALANCED_ENTITY(recorder, category, role, name, entity) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(recorder, category, role, name) ((void)0)
#endif

#if FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 3
/**
 * Open a lexical deep-level CPU zone when that detail is compiled and enabled. Disabled build
 * levels do not evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE_DEEP(recorder, category, role, name)             \
	FLOWUI_DEV_TIMING_ZONE_LEVEL_IMPL(                                            \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Deep,        \
		name, ::FlowUi::devSystems::TimingEntityRef{}, __COUNTER__)
/**
 * Open a deep-level CPU zone attributed to the supplied TimingEntityRef. Disabled build
 * levels do not evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE_DEEP_ENTITY(recorder, category, role, name, entity) \
	FLOWUI_DEV_TIMING_ZONE_LEVEL_IMPL(                                            \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Deep,        \
		name, entity, __COUNTER__)
/**
 * Open a deep-level CPU zone when the recorder pointer is nonnull. Disabled build levels do
 * not evaluate macro arguments.
 */
#define FLOWUI_DEV_TIMING_ZONE_DEEP_IF(recorder, category, role, name)          \
	FLOWUI_DEV_TIMING_ZONE_POINTER_LEVEL_IMPL(                                    \
		recorder, category, role, ::FlowUi::devSystems::CpuTimingLevel::Deep,      \
		name, ::FlowUi::devSystems::TimingEntityRef{}, __COUNTER__)
#else
#define FLOWUI_DEV_TIMING_ZONE_DEEP(recorder, category, role, name) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_DEEP_ENTITY(recorder, category, role, name, entity) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_DEEP_IF(recorder, category, role, name) ((void)0)
#endif

#else

#define FLOWUI_DEV_TIMING_ZONE(recorder, category, role, name) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_ENTITY(recorder, category, role, name, entity) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_IF(recorder, category, role, name) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_BALANCED(recorder, category, role, name) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_BALANCED_ENTITY(recorder, category, role, name, entity) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_BALANCED_IF(recorder, category, role, name) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_DEEP(recorder, category, role, name) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_DEEP_ENTITY(recorder, category, role, name, entity) ((void)0)
#define FLOWUI_DEV_TIMING_ZONE_DEEP_IF(recorder, category, role, name) ((void)0)

#endif
