#pragma once

#include "FlowUi/Private/Providers/storage/flowStorage/FlowStorageSystem.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>

namespace FlowUi::test::unregisterArgumentProbe {

namespace storage = detail::storage;

/** Values observed at the real unregister boundary, including failed attempts. */
struct UnregisterCall {
	storage::SubmissionSerial argument = 0;
	storage::SubmissionSerial expectedAcceptedSerial = 0;
	storage::SubmissionSerial completedWatermark = 0;
	bool returned = false;
};

/** Fixed-capacity observer; a single native fixture owns all access on its platform thread. */
struct Observation {
	std::array<UnregisterCall, 8> calls{};
	storage::FlowStorageSystem* registry = nullptr;
	WindowId target = InvalidWindowId;
	storage::SubmissionSerial acceptedSerial = 0;
	std::size_t callCount = 0;
	std::uint32_t successfulCommitCount = 0;
	bool overflow = false;
	bool armed = false;
};

inline Observation currentObservation{};

/** Observe actual successful target submissions and actual unregister arguments without mutation.
 */
class ScopedProbe final {
public:
	ScopedProbe(storage::FlowStorageSystem& registry, WindowId target) noexcept {
		currentObservation = {};
		currentObservation.registry = &registry;
		currentObservation.target = target;
		currentObservation.armed = true;
	}
	~ScopedProbe() noexcept { currentObservation.armed = false; }
	ScopedProbe(const ScopedProbe&) = delete;
	ScopedProbe& operator=(const ScopedProbe&) = delete;
	/** The observer must enclose all observed frame submissions and unregister attempts. */
	[[nodiscard]] const Observation& observe() const noexcept { return currentObservation; }
};

// Explicit self parameters and the genuine C++ return type preserve the member-call ABI,
// including any hidden result pointer. Recoverable unregister exceptions remain C++ exceptions.
[[nodiscard]] Status realCommitSubmission(storage::FlowStorageSystem* registry,
										  storage::SubmissionReservation&& reservation,
										  storage::SubmissionToken receipt) noexcept
	asm("__real__ZN6FlowUi6detail7storage17FlowStorageSystem16commitSubmissionEONS1_"
		"21SubmissionReservationENS1_15SubmissionTokenE");

[[nodiscard]] Status wrappedCommitSubmission(storage::FlowStorageSystem* registry,
											 storage::SubmissionReservation&& reservation,
											 storage::SubmissionToken receipt) noexcept
	asm("__wrap__ZN6FlowUi6detail7storage17FlowStorageSystem16commitSubmissionEONS1_"
		"21SubmissionReservationENS1_15SubmissionTokenE");

Status wrappedCommitSubmission(storage::FlowStorageSystem* registry,
							   storage::SubmissionReservation&& reservation,
							   storage::SubmissionToken receipt) noexcept {
	auto result = realCommitSubmission(registry, std::move(reservation), receipt);
	if (result && currentObservation.armed && registry == currentObservation.registry &&
		receipt.scope == storage::FrameScope::WindowFrame &&
		receipt.window == currentObservation.target) {
		currentObservation.acceptedSerial =
			std::max(currentObservation.acceptedSerial, receipt.serial);
		++currentObservation.successfulCommitCount;
	}
	return result;
}

void realUnregisterWindow(
	storage::FlowStorageSystem* registry, WindowId window,
	storage::SubmissionSerial
		lastUse) asm("__real__ZN6FlowUi6detail7storage17FlowStorageSystem16unregisterWindowEmm");

void wrappedUnregisterWindow(
	storage::FlowStorageSystem* registry, WindowId window,
	storage::SubmissionSerial
		lastUse) asm("__wrap__ZN6FlowUi6detail7storage17FlowStorageSystem16unregisterWindowEmm");

void wrappedUnregisterWindow(storage::FlowStorageSystem* registry, WindowId window,
							 storage::SubmissionSerial lastUse) {
	UnregisterCall* observed = nullptr;
	if (currentObservation.armed && registry == currentObservation.registry &&
		window == currentObservation.target) {
		if (currentObservation.callCount == currentObservation.calls.size()) {
			currentObservation.overflow = true;
		} else {
			observed = &currentObservation.calls[currentObservation.callCount++];
			observed->argument = lastUse;
			observed->expectedAcceptedSerial = currentObservation.acceptedSerial;
			observed->completedWatermark = registry->completedSerial();
		}
	}
	realUnregisterWindow(registry, window, lastUse);
	if (observed)
		observed->returned = true;
}

} // namespace FlowUi::test::unregisterArgumentProbe
