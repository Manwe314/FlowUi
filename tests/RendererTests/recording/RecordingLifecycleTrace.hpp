#pragma once

#include <cstdint>

namespace FlowUi::test::recording_resources {

/** Cold lifetime events are delivered to storage owned outside the application. */
enum class LifecycleEventKind : std::uint8_t {
	AdmissionStopped,
	WindowOwned,
	GraphicsRetired,
	AcquisitionRetired,
	PresentationRetired,
	PermitIssued,
	PermitConsumed,
	WindowReferencesReleased,
	ProviderChildrenReleased,
	NativePayloadDestroyed,
	AttachmentReleased,
	HostReleased,
	StorageDetached,
	RootsDestroyed,
	Fault,
	NativePayloadCreated,
	TransferAccepted,
	TransferCompleted
};

struct LifecycleEvent {
	std::uint64_t domainIdentity = 0;
	std::uint64_t deviceEpoch = 0;
	std::uint64_t window = 0;
	std::uint64_t generation = 0;
	std::uint64_t attempt = 0;
	LifecycleEventKind kind = LifecycleEventKind::AdmissionStopped;
};

struct LifecycleEventSink {
	void* context = nullptr;
	void (*record)(void*, const LifecycleEvent&) noexcept = nullptr;
};

/** Test observers must enclose all service, native payload, and host lifetimes. */
inline LifecycleEventSink lifecycleEventSink{};

inline void recordLifecycleEvent(LifecycleEvent event) noexcept {
	if (lifecycleEventSink.record)
		lifecycleEventSink.record(lifecycleEventSink.context, event);
}

} // namespace FlowUi::test::recording_resources
