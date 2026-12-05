#pragma once

#include "FlowUi/Private/Core/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererNativeGroupTypes.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererResourceAllocationConcept.hpp"

namespace FlowUi {

/** Complete logical native-resource declaration, including accesses hidden inside native
 * descriptors. */
using NativeResourceUse = detail::storage::ResourceUse;
/** Typed generation-checked registered native group identity. */
template <typename Group>
using NativeObjectGroupHandle = detail::storage::NativeObjectGroupHandle<Group>;
/** Terminal CPU binding release reason; registered graphics assets still retire through storage. */
enum class NativeViewportReleaseReason : uint8_t {
	RegistrationFailed,
	Removed,
	WindowClosed,
	DeviceLost
};
/** Registered native asset visibility; shared groups may depend only on compatible shared
 * resources. */
enum class NativeGroupScope : uint8_t { WindowLocal, AppShared };

namespace detail::renderer {
struct NativeResourceAccessFactory;
}

/** Sole CPU owner of a registered native group's owner reference, enclosed by the App lifetime. */
template <typename Group>
class NativeObjectGroupOwner {
public:
	NativeObjectGroupOwner() noexcept = default;
	~NativeObjectGroupOwner() noexcept { releaseOwner(); }
	NativeObjectGroupOwner(const NativeObjectGroupOwner&) = delete;
	NativeObjectGroupOwner& operator=(const NativeObjectGroupOwner&) = delete;
	NativeObjectGroupOwner(NativeObjectGroupOwner&& other) noexcept
		: owner_(std::exchange(other.owner_, nullptr)), handle_(std::exchange(other.handle_, {})),
		  release_(other.release_) {}
	NativeObjectGroupOwner& operator=(NativeObjectGroupOwner&& other) noexcept {
		if (this != &other) {
			releaseOwner();
			owner_ = std::exchange(other.owner_, nullptr);
			handle_ = std::exchange(other.handle_, {});
			release_ = other.release_;
		}
		return *this;
	}
	/** Borrow the identity used by complete producer use declarations. */
	[[nodiscard]] NativeObjectGroupHandle<Group> handle() const noexcept { return handle_; }
	[[nodiscard]] explicit operator bool() const noexcept { return static_cast<bool>(handle_); }
	/** Release only the owner reference; storage preserves every accepted use and dependency. */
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

/** Preparation-scoped typed native-group adoption and lookup; submissions remain owned by FlowUi.
 */
class NativeResourceAccess {
public:
	/** Observe the first ignored native resource preparation error. */
	[[nodiscard]] Status status() const noexcept { return failure_; }
	/** Adopt one complete native lifetime unit; a failed adoption leaves the candidate owned by the
	 * caller. */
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
	/** Borrow a typed group only while its owner/reference is retained in the current domain. */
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

} // namespace FlowUi
