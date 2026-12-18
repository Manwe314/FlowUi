#pragma once

#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"

#include <cstdint>
#include <type_traits>
#include <utility>
#include <variant>

namespace FlowUi::detail::renderer {

/** Native disposal eligibility, deliberately independent of successful completion. */
enum class TerminalDisposition : uint8_t { NoNativeWork, Drained, DeviceLost };
/** Assurance of target resource retirement, not physical display completion. */
enum class RetirementAssurance : uint8_t { NotApplicable, Exact, Compatibility };
/** Private monotonic lifetime of a terminal release certification. */
enum class TerminalReleasePhase : uint8_t { Running, Preparing, Prepared, Disposing, Destroyed };
/** Stable attribution for non-allocating terminal diagnostics. */
enum class TerminalReleaseStage : uint8_t {
	None,
	ThreadValidation,
	AdmissionClose,
	CpuQuiescence,
	CapabilityReturn,
	Graphics,
	Acquisition,
	Presentation,
	Authorization,
	ProducerRelease,
	StorageDisposal,
	TargetRelease,
	Roots,
	Complete
};

/** Exact owner identities captured before a permit is issued. */
struct TerminalReleaseBinding {
	const void* provider = nullptr;
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
	uint64_t storageIdentity = 0;
	uint64_t storageAttachmentGeneration = 0;
	uint64_t attemptIdentity = 0;
	uint64_t ownedWindowRevision = 0;
};

/** Cold, fixed-size observation. Observing this value conveys no disposal authority. */
struct TerminalReleaseSnapshot {
	TerminalReleaseBinding binding{};
	FlowUiError error{};
	uint64_t failingGeneration = 0;
	WindowId failingWindow = InvalidWindowId;
	uint32_t pendingPreparations = 0;
	uint32_t pendingOutputs = 0;
	uint32_t pendingAcquisitions = 0;
	uint32_t ownedWindows = 0;
	uint32_t readyWindows = 0;
	uint32_t pendingGenerations = 0;
	uint32_t pendingTransfers = 0;
	uint32_t pendingReadbacks = 0;
	uint32_t pendingCpuPublishers = 0;
	TerminalReleaseStage stage = TerminalReleaseStage::None;
	TerminalReleasePhase phase = TerminalReleasePhase::Running;
	TerminalDisposition disposition = TerminalDisposition::NoNativeWork;
	RetirementAssurance assurance = RetirementAssurance::NotApplicable;
	bool authoritativeNativeLoss = false;
};

class TerminalReleaseAuthority;
class TerminalReleasePermit;
class TerminalDisposalAccess;

/** Stable provider-owned certification; its owner encloses every borrowed permit/access. */
class TerminalReleaseState final {
public:
	TerminalReleaseState() noexcept = default;
	TerminalReleaseState(const TerminalReleaseState&) = delete;
	TerminalReleaseState& operator=(const TerminalReleaseState&) = delete;
	/** Observe lifecycle without acquiring authority. */
	[[nodiscard]] TerminalReleasePhase phase() const noexcept { return phase_; }
	/** Observe the currently certified identities. */
	[[nodiscard]] const TerminalReleaseBinding& binding() const noexcept { return binding_; }
	/** Observe the certified disposition. */
	[[nodiscard]] TerminalDisposition disposition() const noexcept { return disposition_; }
	/** Observe target resource retirement assurance. */
	[[nodiscard]] RetirementAssurance assurance() const noexcept { return assurance_; }

private:
	friend class TerminalReleaseAuthority;
	friend class TerminalDisposalAccess;
	TerminalReleaseBinding binding_{};
	TerminalReleasePhase phase_ = TerminalReleasePhase::Running;
	TerminalDisposition disposition_ = TerminalDisposition::NoNativeWork;
	RetirementAssurance assurance_ = RetirementAssurance::NotApplicable;
};

/** Affine permission to begin disposal; never usable as successful work completion. */
class TerminalReleasePermit final {
public:
	TerminalReleasePermit() noexcept = default;
	TerminalReleasePermit(const TerminalReleasePermit&) = delete;
	TerminalReleasePermit& operator=(const TerminalReleasePermit&) = delete;
	TerminalReleasePermit(TerminalReleasePermit&& other) noexcept
		: binding_(other.binding_), state_(std::exchange(other.state_, nullptr)) {}
	TerminalReleasePermit& operator=(TerminalReleasePermit&& other) noexcept {
		if (this != &other) {
			state_ = std::exchange(other.state_, nullptr);
			binding_ = other.binding_;
		}
		return *this;
	}
	/** Whether this value carries an unconsumed owner reference. */
	[[nodiscard]] explicit operator bool() const noexcept { return state_ != nullptr; }

private:
	friend class TerminalReleaseAuthority;
	TerminalReleasePermit(TerminalReleaseState& state, TerminalReleaseBinding binding) noexcept
		: binding_(binding), state_(&state) {}
	TerminalReleaseBinding binding_{};
	TerminalReleaseState* state_ = nullptr;
};

/** Waiting conveys no authority. The selected owner must retain the complete binding. */
struct TerminalReleasePending final {};
using TerminalReleaseProgress = std::variant<TerminalReleasePending, TerminalReleasePermit>;

/** Only an issued permit can authorize disposal, including after deferred preparation. */
template <bool mayDefer>
using ReleaseResult =
	Result<std::conditional_t<mayDefer, TerminalReleaseProgress, TerminalReleasePermit>>;

/** Scoped non-owning access to one durable Disposing certification. */
class TerminalDisposalAccess final {
public:
	TerminalDisposalAccess() noexcept = default;
	/** Verify the exact registry and live provider certification before storage mutation. */
	[[nodiscard]] Status validateFor(uint64_t storageIdentity, uint64_t graphicsDomainIdentity,
									 uint64_t deviceEpoch) const noexcept;
	/** Observe the terminal outcome without manufacturing a completion proof. */
	[[nodiscard]] TerminalDisposition disposition() const noexcept { return disposition_; }
	/** Observe the target retirement quality used by this disposal. */
	[[nodiscard]] RetirementAssurance assurance() const noexcept { return assurance_; }
	/** Whether this view refers to a live certification in its required phase. */
	[[nodiscard]] explicit operator bool() const noexcept {
		return state_ && state_->phase_ == TerminalReleasePhase::Disposing &&
			   state_->binding_.provider == binding_.provider &&
			   state_->binding_.attemptIdentity == binding_.attemptIdentity;
	}

private:
	friend class TerminalReleaseAuthority;
	TerminalDisposalAccess(const TerminalReleaseState& state) noexcept
		: binding_(state.binding_), state_(&state), disposition_(state.disposition_),
		  assurance_(state.assurance_) {}
	TerminalReleaseBinding binding_{};
	const TerminalReleaseState* state_ = nullptr;
	TerminalDisposition disposition_ = TerminalDisposition::NoNativeWork;
	RetirementAssurance assurance_ = RetirementAssurance::NotApplicable;
};

inline Status TerminalDisposalAccess::validateFor(uint64_t storageIdentity,
												  uint64_t graphicsDomainIdentity,
												  uint64_t deviceEpoch) const noexcept {
	if (!*this || storageIdentity == 0 || binding_.storageIdentity != storageIdentity ||
		binding_.graphicsDomainIdentity != graphicsDomainIdentity ||
		binding_.deviceEpoch != deviceEpoch ||
		state_->binding_.storageIdentity != binding_.storageIdentity ||
		state_->binding_.storageAttachmentGeneration != binding_.storageAttachmentGeneration ||
		state_->binding_.graphicsDomainIdentity != binding_.graphicsDomainIdentity ||
		state_->binding_.deviceEpoch != binding_.deviceEpoch)
		return unexpectedError(
			makeError(ErrorCode::InternalInvariantBroken, ErrorSite::StorageShutdown));
	return {};
}

} // namespace FlowUi::detail::renderer
