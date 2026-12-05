#pragma once

#include "FlowUi/Private/Contracts/renderer/RendererTeardownTypes.hpp"

namespace FlowUi::detail::renderer {

/** Trusted selected-provider/owned-fixture boundary for terminal native evidence. */
class TerminalReleaseAuthority final {
public:
	/** Issue one attempt-bound permit only after the provider establishes complete eligibility. */
	[[nodiscard]] static Result<TerminalReleasePermit>
	prepare(TerminalReleaseState& state, TerminalReleaseBinding binding,
			TerminalDisposition disposition, RetirementAssurance assurance) noexcept {
		if (state.phase_ == TerminalReleasePhase::Disposing ||
			state.phase_ == TerminalReleasePhase::Destroyed || binding.provider == nullptr ||
			binding.attemptIdentity == 0 ||
			binding.attemptIdentity <= state.binding_.attemptIdentity)
			return invalid();
		state.binding_ = binding;
		state.disposition_ = disposition;
		state.assurance_ = assurance;
		state.phase_ = TerminalReleasePhase::Prepared;
		return TerminalReleasePermit{state, binding};
	}
	/** Invalidate earlier unconsumed evidence before a new non-destructive attempt. */
	[[nodiscard]] static Status beginPreparation(TerminalReleaseState& state) noexcept {
		if (state.phase_ == TerminalReleasePhase::Disposing ||
			state.phase_ == TerminalReleasePhase::Destroyed)
			return unexpectedError(invalidError());
		state.phase_ = TerminalReleasePhase::Preparing;
		return {};
	}
	/** Consume once, validating the current owner set and attachment before any release. */
	[[nodiscard]] static Status beginDisposal(TerminalReleaseState& state,
											  TerminalReleasePermit&& permit,
											  TerminalReleaseBinding current) noexcept {
		if (state.phase_ != TerminalReleasePhase::Prepared || permit.state_ != &state ||
			!sameBinding(state.binding_, permit.binding_) || !sameBinding(state.binding_, current))
			return unexpectedError(invalidError());
		permit.state_ = nullptr;
		state.phase_ = TerminalReleasePhase::Disposing;
		return {};
	}
	/** Borrow the one durable certification; this never creates a second owning permit. */
	[[nodiscard]] static Result<TerminalDisposalAccess>
	access(const TerminalReleaseState& state) noexcept {
		if (state.phase_ != TerminalReleasePhase::Disposing)
			return unexpectedError(invalidError());
		return TerminalDisposalAccess{state};
	}
	/** Track authorized monotonic owner removal without invalidating existing scoped access. */
	[[nodiscard]] static Status advanceOwnedWindowRevision(TerminalReleaseState& state,
														   uint64_t nextRevision) noexcept {
		if (state.phase_ != TerminalReleasePhase::Disposing ||
			nextRevision <= state.binding_.ownedWindowRevision)
			return unexpectedError(invalidError());
		state.binding_.ownedWindowRevision = nextRevision;
		return {};
	}
	/** Finish only after the selected provider verifies that every child and borrower is gone. */
	static void finish(TerminalReleaseState& state) noexcept {
		state.phase_ = TerminalReleasePhase::Destroyed;
	}
	/** Whether child release may consult this live certification. */
	[[nodiscard]] static bool disposing(const TerminalReleaseState& state) noexcept {
		return state.phase_ == TerminalReleasePhase::Disposing;
	}

private:
	[[nodiscard]] static bool sameBinding(const TerminalReleaseBinding& first,
										  const TerminalReleaseBinding& second) noexcept {
		return first.provider == second.provider &&
			   first.graphicsDomainIdentity == second.graphicsDomainIdentity &&
			   first.deviceEpoch == second.deviceEpoch &&
			   first.storageIdentity == second.storageIdentity &&
			   first.storageAttachmentGeneration == second.storageAttachmentGeneration &&
			   first.attemptIdentity == second.attemptIdentity &&
			   first.ownedWindowRevision == second.ownedWindowRevision;
	}
	[[nodiscard]] static FlowUiError invalidError() noexcept {
		return makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppDestroyWindow);
	}
	[[nodiscard]] static Result<TerminalReleasePermit> invalid() noexcept {
		return unexpectedError(invalidError());
	}
};

} // namespace FlowUi::detail::renderer
