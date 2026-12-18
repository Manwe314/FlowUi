#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"

#include <concepts>
#include <memory>
#include <type_traits>

namespace FlowUi::detail::storage {

/** @brief Identify one independently replaceable native group.
 * Obtain the handle from its owner. Resolve it in the current preparation
 * context before use, since retirement can invalidate a well-formed handle. */
template <typename Group>
struct NativeObjectGroupHandle {
	/** Slot and generation of the adopted renderer object. */
	RendererObjectHandle registration{};
	/** Nonzero identity of the registry owning this registration. */
	uint64_t storageDomainIdentity = 0;
	/** Nonzero graphics domain that can use the native objects. */
	uint64_t graphicsDomainIdentity = 0;
	/** Nonzero device generation within that graphics domain. */
	uint64_t deviceEpoch = 0;
	/** Check registration bits and nonzero domain and epoch values without testing liveness. */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return bool(registration) && storageDomainIdentity != 0 && graphicsDomainIdentity != 0 &&
			   deviceEpoch != 0;
	}
	/** Compare the registration, both domains and the device generation. */
	[[nodiscard]] constexpr bool
	operator==(const NativeObjectGroupHandle&) const noexcept = default;
};

template <typename Group>
inline constexpr unsigned char nativeObjectGroupTypeIdentity = 0;

/** Whether private native cost is measured, estimated, or unavailable. */
enum class NativeCostAccuracy : uint8_t { Unavailable, Estimated, Known };

/** Exact observer surface for a group's declared native graphics owner. */
template <typename Group>
concept NativeObjectGroupDomainConcept = requires(const Group& observed) {
	{ observed.graphicsDomainIdentity() } noexcept -> std::same_as<uint64_t>;
	{ observed.graphicsDeviceEpoch() } noexcept -> std::same_as<uint64_t>;
};

/** Cost of private owned native assets, excluding separately registered dependency backing. */
struct NativeGroupAllocationFacts {
	uint64_t allocatedBytes = 0;
	NativeCostAccuracy accuracy = NativeCostAccuracy::Unavailable;
};

/** Provider-owned CPU heap backing beyond the registered sizeof(Group) wrapper. */
struct NativeGroupMetadataFacts {
	uint64_t liveBytes = 0;
	uint64_t capacityBytes = 0;
};

/** Internal typed-adoption description; construction is a nonthrowing ownership transfer. */
struct NativeObjectGroupDesc {
	std::span<const ResourceUse> dependencies{};
	void* candidate = nullptr;
	const void* typeIdentity = nullptr;
	void (*construct)(void*, void*) noexcept = nullptr;
	void (*destroy)(void*) noexcept = nullptr;
	size_t bytes = 0;
	size_t alignment = 0;
	NativeGroupAllocationFacts nativeAllocation{};
	NativeGroupMetadataFacts metadata{};
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
	WindowId window = InvalidWindowId;
	StringId debugName = 0;
};

/** Retain the registration through the ordinary resource-use/submission protocol. */
template <typename Group>
[[nodiscard]] constexpr ResourceUse useOf(NativeObjectGroupHandle<Group> handle) noexcept {
	return ResourceUse{ResourceKind::RendererObject, handle.registration.packed(),
					   handle.storageDomainIdentity, handle.graphicsDomainIdentity,
					   handle.deviceEpoch};
}

} // namespace FlowUi::detail::storage
