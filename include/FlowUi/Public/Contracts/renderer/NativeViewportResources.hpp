#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererNativeGroupTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"

namespace FlowUi {

/** @addtogroup flowui_viewport_manager
 * @{
 */

/**
 * @brief Logical resource declaration, including objects reached through native descriptors.
 *
 * For an adopted group use `useOf(owner.handle())` to preserve the renderer object kind,
 * packed registration, storage and graphics domains, and device epoch together.
 * A declaration identifies a dependency. Storage retains it when the use is admitted.
 */
using NativeResourceUse = detail::storage::ResourceUse;
/**
 * @brief Non-owning identity of one registered group of type Group.
 *
 * A valid registration and nonzero storage domain, graphics domain and device epoch
 * make the handle well formed. Use NativeResourceAccess::group() to check a live borrow.
 */
template <typename Group>
using NativeObjectGroupHandle = detail::storage::NativeObjectGroupHandle<Group>;
/** @brief Reason for releasing a CPU binding. Storage retires graphics assets separately. */
enum class NativeViewportReleaseReason : uint8_t {
	RegistrationFailed, /**< The candidate was owned but registration never committed. */
	Removed, /**< The registered producer was removed. */
	WindowClosed, /**< The owning window is shutting down. */
	DeviceLost /**< The graphics device was lost. */
};
/** @brief Visibility of an adopted group within one graphics domain and device epoch. */
enum class NativeGroupScope : uint8_t {
	WindowLocal, /**< Only the adopting window may use the group. */
	AppShared /**< Compatible windows may share the group. All dependencies must also be shared. */
};

namespace detail::renderer {
struct NativeResourceAccessFactory;
}

/**
 * @brief Sole owner of the application's reference to a registered native group.
 *
 * Reset or destroy the owner while its storage service is alive. Storage keeps the
 * group alive independently for outstanding dependencies and accepted work.
 */
template <typename Group>
class NativeObjectGroupOwner {
public:
	/** @brief Construct an empty owner. */
	NativeObjectGroupOwner() noexcept = default;
	/** @brief Attempt reset() and report any failure through the error event stream. */
	~NativeObjectGroupOwner() noexcept { releaseOwner(); }
	/** @brief Ownership cannot be duplicated by construction. */
	NativeObjectGroupOwner(const NativeObjectGroupOwner&) = delete;
	/** @brief Ownership cannot be duplicated by assignment. */
	NativeObjectGroupOwner& operator=(const NativeObjectGroupOwner&) = delete;
	/** @brief Take the reference and leave the source empty. */
	NativeObjectGroupOwner(NativeObjectGroupOwner&& other) noexcept
		: owner_(std::exchange(other.owner_, nullptr)), handle_(std::exchange(other.handle_, {})),
		  release_(other.release_) {}
	/** @brief Release the previous reference, reporting failure, then take the source reference. */
	NativeObjectGroupOwner& operator=(NativeObjectGroupOwner&& other) noexcept {
		if (this != &other) {
			releaseOwner();
			owner_ = std::exchange(other.owner_, nullptr);
			handle_ = std::exchange(other.handle_, {});
			release_ = other.release_;
		}
		return *this;
	}
	/** @brief Borrow the identity used by complete producer use declarations. */
	[[nodiscard]] NativeObjectGroupHandle<Group> handle() const noexcept { return handle_; }
	/** @brief Check whether the owner holds a well-formed registration handle. */
	[[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(handle_); }
	/**
	 * @brief Drop the owner's reference without invalidating accepted uses.
	 * @return Success for an empty or released owner. Failure preserves the handle for retry.
	 */
	[[nodiscard]] Status reset() noexcept {
		if (!handle_)
			return {};
		const auto result = release_(owner_, handle_.registration);
		if (result) {
			handle_ = {};
			owner_ = nullptr;
		}
		return result;
	}

private:
	friend class NativeResourceAccess;
	void releaseOwner() noexcept {
		const auto status = reset();
		if (!status)
			detail::reportErrorEvent({.error = status.error(), .kind = ErrorEventKind::Reported});
	}
	void* owner_ = nullptr;
	NativeObjectGroupHandle<Group> handle_{};
	Status (*release_)(void*, detail::storage::RendererObjectHandle) noexcept = nullptr;
};

/**
 * @brief Adopt and borrow native groups during synchronous viewport preparation.
 *
 * FlowUi owns submission. Errors are latched even if a callback ignores the result.
 */
class NativeResourceAccess {
public:
	/** @brief Observe the first preparation error, or success if none has occurred. */
	[[nodiscard]] Status status() const noexcept { return failure_; }
	/**
	 * @brief Transfer one complete lifetime unit to storage.
	 *
	 * The dependency span is read during this call. Include every referenced resource,
	 * including descriptor dependencies, and use matching graphics domain and device epoch.
	 * @return A unique owner on success. A failed adoption leaves the candidate with the caller.
	 */
	template <typename Group>
		requires detail::renderer::RendererOwnedPayloadConcept<Group>
	[[nodiscard]] Result<NativeObjectGroupOwner<Group>>
	adopt(Group&& candidate, std::span<const NativeResourceUse> dependencies = {},
		  NativeGroupScope scope = NativeGroupScope::WindowLocal) noexcept {
		if (!adopt_)
			return unexpectedError(
				latch(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare)));
		if (scope != NativeGroupScope::WindowLocal && scope != NativeGroupScope::AppShared)
			return unexpectedError(latch(
				makeError(ErrorCode::ViewportConfigurationInvalid, ErrorSite::ViewportPrepare)));
		uint64_t domain = domainIdentity_, epoch = deviceEpoch_;
		if constexpr (
			requires { candidate.graphicsDomainIdentity(); } ||
			requires { candidate.graphicsDeviceEpoch(); }) {
			static_assert(detail::storage::NativeObjectGroupDomainConcept<Group>,
						  "Native group domain and epoch observers must both return exact noexcept "
						  "uint64_t values");
			domain = candidate.graphicsDomainIdentity();
			epoch = candidate.graphicsDeviceEpoch();
		}
		detail::storage::NativeGroupAllocationFacts allocation{};
		if constexpr (requires(const Group& observed) {
						  {
							  observed.nativeAllocationFacts()
						  } noexcept -> std::same_as<detail::storage::NativeGroupAllocationFacts>;
					  })
			allocation = candidate.nativeAllocationFacts();
		detail::storage::NativeGroupMetadataFacts metadata{};
		if constexpr (requires(const Group& observed) {
						  {
							  observed.metadataMemoryFacts()
						  } noexcept -> std::same_as<detail::storage::NativeGroupMetadataFacts>;
					  })
			metadata = candidate.metadataMemoryFacts();
		const detail::storage::NativeObjectGroupDesc description{
			.dependencies = dependencies,
			.candidate = &candidate,
			.typeIdentity = &detail::storage::nativeObjectGroupTypeIdentity<Group>,
			.construct =
				+[](void* destination, void* source) noexcept {
					std::construct_at(static_cast<Group*>(destination),
									  std::move(*static_cast<Group*>(source)));
				},
			.destroy =
				+[](void* payload) noexcept { std::destroy_at(static_cast<Group*>(payload)); },
			.bytes = sizeof(Group),
			.alignment = alignof(Group),
			.nativeAllocation = allocation,
			.metadata = metadata,
			.graphicsDomainIdentity = domain,
			.deviceEpoch = epoch,
			.window = scope == NativeGroupScope::AppShared ? InvalidWindowId : window_};
		const auto adopted = adopt_(state_, description, frame_);
		if (!adopted)
			return unexpectedError(latch(adopted.error()));
		NativeObjectGroupOwner<Group> owner{};
		owner.owner_ = state_;
		owner.handle_ = {*adopted, frame_.domainIdentity, domainIdentity_, deviceEpoch_};
		owner.release_ = release_;
		return owner;
	}
	/**
	 * @brief Borrow a live group for this preparation only.
	 * @return A pointer valid while retained during this callback, or null on failure.
	 * A foreign storage or graphics domain, stale device epoch, invalid registration or
	 * failed borrow validation latches an error in status().
	 */
	template <typename Group>
	[[nodiscard]] const Group* group(NativeObjectGroupHandle<Group> handle) const noexcept {
		if (!view_) {
			latch(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ViewportPrepare));
			return nullptr;
		}
		if (handle.storageDomainIdentity != frame_.domainIdentity ||
			handle.graphicsDomainIdentity != domainIdentity_ ||
			handle.deviceEpoch != deviceEpoch_) {
			latch(makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
			return nullptr;
		}
		const auto view = view_(state_, handle.registration,
								&detail::storage::nativeObjectGroupTypeIdentity<Group>, frame_);
		if (!view) {
			latch(view.error());
			return nullptr;
		}
		const auto* group = static_cast<const Group*>(*view);
		if constexpr (requires {
						  { group->validateBorrow() } noexcept -> std::same_as<Status>;
					  }) {
			const auto valid = group->validateBorrow();
			if (!valid) {
				latch(valid.error());
				return nullptr;
			}
		}
		return group;
	}

private:
	friend struct detail::renderer::NativeResourceAccessFactory;
	FlowUiError latch(FlowUiError error) const noexcept {
		if (failure_)
			failure_ = unexpectedError(error);
		return error;
	}
	mutable Status failure_{};
	void* state_ = nullptr;
	Result<detail::storage::RendererObjectHandle> (*adopt_)(
		void*, const detail::storage::NativeObjectGroupDesc&,
		const detail::storage::FrameToken&) noexcept = nullptr;
	Result<const void*> (*view_)(void*, detail::storage::RendererObjectHandle, const void*,
								 const detail::storage::FrameToken&) noexcept = nullptr;
	Status (*release_)(void*, detail::storage::RendererObjectHandle) noexcept = nullptr;
	uint64_t domainIdentity_ = 0, deviceEpoch_ = 0;
	WindowId window_ = InvalidWindowId;
	detail::storage::FrameToken frame_{};
};

/** @} */
} // namespace FlowUi
