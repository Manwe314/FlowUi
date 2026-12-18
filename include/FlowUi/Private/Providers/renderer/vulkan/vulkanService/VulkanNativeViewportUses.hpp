#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Public/Providers/renderer/vulkan/NativeUse.hpp"
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
#include "devSystems/devMonitoringAndReporting/memory/DevContainerMemory.hpp"
#endif

#include <algorithm>
#include <limits>
#include <span>
#include <vector>

namespace FlowUi::detail::renderer {

/** Owns observation metadata for a Vulkan device. The application owns the observed GPU objects. */
class VulkanNativeViewportUses {
	struct Use {
		storage::FrameToken frame{};
		storage::SubmissionToken submission{};
		vulkan::NativeUseReceipt receipt{};
		ViewportId producer{};
		vulkan::NativeUseState state = vulkan::NativeUseState::Pending;
		bool offered = false;
		bool retained = false;
	};

	struct Cleanup {
		vulkan::NativeCleanupAction action{};
		vulkan::NativeCleanupRegistration registration{};
	};

public:
	static constexpr size_t maximumUses = 4096;

	/** Reserve every raw participant before handing any callback its use receipt. */
	[[nodiscard]] Status reserve(const storage::FrameToken& frame, uint64_t graphicsDomain,
								 uint64_t deviceEpoch, std::span<const ViewportId> producers) noexcept try {
		if (producers.empty())
			return {};
		if (!frame || !graphicsDomain || !deviceEpoch || !frame.domainIdentity ||
			(frame.scope != storage::FrameScope::WindowFrame &&
			 frame.scope != storage::FrameScope::OffscreenJob) ||
			std::ranges::any_of(uses_, [&frame](const Use& use) { return sameFrame(use.frame, frame); }))
			return invalidUse();
		if (producers.size() > maximumUses - uses_.size())
			return unexpectedError(makeError(ErrorCode::FrameCapacityExceeded, ErrorSite::ViewportPrepare));
		if (producers.size() > std::numeric_limits<uint64_t>::max() - nextUseIdentity_)
			return unexpectedError(makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::ViewportPrepare));
		for (size_t index = 0; index < producers.size(); ++index) {
			const auto producer = producers[index];
			const auto previous = producers.first(index);
			if (!producer || std::ranges::find(previous, producer) != previous.end())
				return invalidUse();
		}
		const auto requiredCapacity = uses_.size() + producers.size();
		if (requiredCapacity > uses_.capacity()) {
			const auto growth = std::min(maximumUses, uses_.capacity() * 2u);
			uses_.reserve(std::max(requiredCapacity, growth));
		}
		for (const auto producer : producers)
			uses_.emplace_back(Use{.frame = frame,
								   .receipt = {graphicsDomain, deviceEpoch, nextUseIdentity_++},
								   .producer = producer});
		return {};
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
	}

	/** Offer the receipt for this exact reserved participant. */
	[[nodiscard]] Result<vulkan::NativeUseReceipt> expose(const storage::FrameToken& frame,
													  ViewportId producer) noexcept {
		const auto found = std::ranges::find_if(uses_, [&](const Use& use) {
			return use.producer == producer && sameFrame(use.frame, frame) &&
				   use.state == vulkan::NativeUseState::Pending;
		});
		if (found == uses_.end())
			return invalidUse();
		found->offered = true;
		return found->receipt;
	}

	[[nodiscard]] Status retain(vulkan::NativeUseReceipt receipt) noexcept {
		const auto found = findUse(receipt);
		if (found == uses_.end() || !found->offered || found->retained)
			return invalidUse();
		found->retained = true;
		return {};
	}

	[[nodiscard]] Result<vulkan::NativeUseSnapshot> poll(vulkan::NativeUseReceipt receipt) const noexcept {
		const auto found = std::ranges::find(uses_, receipt, &Use::receipt);
		if (found == uses_.end() || !found->retained)
			return invalidUse();
		return vulkan::NativeUseSnapshot{
			.source = {found->frame.window, found->producer, found->frame.domainIdentity},
			.frameEpoch = found->frame.epoch,
			.submissionSerial = found->submission.serial,
			.state = found->state,
			.offscreen = found->frame.scope == storage::FrameScope::OffscreenJob};
	}

	[[nodiscard]] Status release(vulkan::NativeUseReceipt receipt) noexcept {
		const auto found = findUse(receipt);
		if (found == uses_.end() || !found->retained)
			return invalidUse();
		found->retained = false;
		if (retired(found->state))
			uses_.erase(found);
		return {};
	}

	/** Attach exact acceptance evidence without allocating. */
	void accept(const storage::FrameToken& frame, storage::SubmissionToken submission) noexcept {
		bind(frame, submission, vulkan::NativeUseState::Accepted);
	}

	/** Record a submit whose native execution cannot be excluded. */
	void markUncertain(const storage::FrameToken& frame, storage::SubmissionToken submission) noexcept {
		bind(frame, submission, vulkan::NativeUseState::Uncertain);
	}

	/** Mark only references the work protocol has irrevocably excluded from submission. */
	void discard(const storage::FrameToken& frame) noexcept {
		for (auto& use : uses_)
			if (sameFrame(use.frame, frame) && use.state == vulkan::NativeUseState::Pending)
				use.state = vulkan::NativeUseState::Discarded;
		collectUnobserved();
	}

	/** Consume exact driver fence evidence for accepted work. */
	void complete(storage::SubmissionToken submission) noexcept {
		if (!submission)
			return;
		for (auto& use : uses_)
			if (use.submission == submission && use.state == vulkan::NativeUseState::Accepted)
				use.state = vulkan::NativeUseState::Completed;
		collectUnobserved();
	}

	/** Called only after provider terminal certification has been consumed. */
	void authorizeTerminalCleanup() noexcept {
		for (auto& use : uses_)
			if (!retired(use.state))
				use.state = vulkan::NativeUseState::TerminalCleanupAuthorized;
		collectUnobserved();
	}

	/** Mint only after the provider has successfully removed the exact producer binding. */
	[[nodiscard]] static vulkan::NativeRetirementReceipt detached(ViewportImageSource source,
															 uint64_t graphicsDomain, uint64_t deviceEpoch) noexcept {
		return {source, graphicsDomain, deviceEpoch};
	}

	/** Observe only obligations of one exact, detached producer generation. */
	[[nodiscard]] bool retired(const vulkan::NativeRetirementReceipt& receipt) const noexcept {
		return std::ranges::none_of(uses_, [&receipt](const Use& use) {
			return use.receipt.graphicsDomainIdentity_ == receipt.graphicsDomainIdentity_ &&
				   use.receipt.deviceEpoch_ == receipt.deviceEpoch_ &&
				   use.frame.domainIdentity == receipt.source_.storageDomainIdentity &&
				   use.frame.window == receipt.source_.window && use.producer == receipt.source_.producer &&
				   !retired(use.state);
		});
	}

	[[nodiscard]] Result<vulkan::NativeCleanupRegistration>
	registerCleanup(uint64_t graphicsDomain, uint64_t deviceEpoch, vulkan::NativeCleanupAction action) noexcept try {
		if (!graphicsDomain || !deviceEpoch || !action.release)
			return invalidUse();
		if (nextCleanupIdentity_ == std::numeric_limits<uint64_t>::max())
			return unexpectedError(makeError(ErrorCode::IdentitySpaceExhausted, ErrorSite::AppDestroyWindow));
		const vulkan::NativeCleanupRegistration registration{graphicsDomain, deviceEpoch, nextCleanupIdentity_};
		cleanup_.emplace_back(Cleanup{.action = action, .registration = registration});
		++nextCleanupIdentity_;
		return registration;
	} catch (...) {
		return unexpectedError(currentExceptionError(ErrorSite::AppDestroyWindow));
	}

	[[nodiscard]] Status unregisterCleanup(vulkan::NativeCleanupRegistration registration) noexcept {
		const auto found = std::ranges::find(cleanup_, registration, &Cleanup::registration);
		if (found == cleanup_.end())
			return invalidUse();
		cleanup_.erase(found);
		return {};
	}

	/** Complete callbacks in reverse registration order. A failure remains at the front of retry. */
	[[nodiscard]] Status releaseChildren() noexcept {
		while (!cleanup_.empty()) {
			const auto action = cleanup_.back().action;
			if (const auto released = action.release(action.state); !released)
				return released;
			cleanup_.pop_back();
		}
		return {};
	}

	[[nodiscard]] bool hasCleanupActions() const noexcept { return !cleanup_.empty(); }

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Account for the provider's registration tables and their retained backing. */
	void appendMemory(devSystems::DevContainerMemoryAccumulator& memory) const noexcept {
		memory.add(uses_);
		memory.add(cleanup_);
	}
#endif

private:
	[[nodiscard]] static decltype(unexpectedError(FlowUiError{})) invalidUse() noexcept {
		return unexpectedError(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
	}

	[[nodiscard]] static bool sameFrame(const storage::FrameToken& first,
										 const storage::FrameToken& second) noexcept {
		return first.window == second.window && first.domainIdentity == second.domainIdentity &&
			   first.epoch == second.epoch && first.frameSlot == second.frameSlot &&
			   first.frameNumber == second.frameNumber && first.scope == second.scope;
	}

	[[nodiscard]] static bool retired(vulkan::NativeUseState state) noexcept {
		return vulkan::NativeUseSnapshot{.state = state}.retired();
	}

	[[nodiscard]] std::vector<Use>::iterator findUse(vulkan::NativeUseReceipt receipt) noexcept {
		return std::ranges::find(uses_, receipt, &Use::receipt);
	}

	void bind(const storage::FrameToken& frame, storage::SubmissionToken submission,
			  vulkan::NativeUseState state) noexcept {
		for (auto& use : uses_)
			if (sameFrame(use.frame, frame) && use.state == vulkan::NativeUseState::Pending) {
				use.submission = submission;
				use.state = state;
			}
	}

	void collectUnobserved() noexcept {
		std::erase_if(uses_, [](const Use& use) { return !use.retained && retired(use.state); });
	}

	std::vector<Use> uses_{};
	std::vector<Cleanup> cleanup_{};
	uint64_t nextUseIdentity_ = 1;
	uint64_t nextCleanupIdentity_ = 1;
};

} // namespace FlowUi::detail::renderer
