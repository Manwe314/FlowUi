#pragma once

#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Core/errorManagement/ErrorValue.hpp"
#include "FlowUi/Public/Core/errorManagement/Result.hpp"

namespace FlowUi {
class AppService;
namespace detail::renderer {
class VulkanNativeViewportUses;
class VulkanRendererService;
}
}

namespace FlowUi::vulkan {

/** An exact provider observation offered by one native viewport attempt. */
class NativeUseReceipt {
public:
	NativeUseReceipt() noexcept = default;
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return graphicsDomainIdentity_ != 0 && deviceEpoch_ != 0 && value_ != 0;
	}
	[[nodiscard]] constexpr bool operator==(const NativeUseReceipt&) const noexcept = default;

private:
	friend class ::FlowUi::detail::renderer::VulkanNativeViewportUses;
	constexpr NativeUseReceipt(uint64_t domain, uint64_t epoch, uint64_t identity) noexcept
		: graphicsDomainIdentity_(domain), deviceEpoch_(epoch), value_(identity) {}
	uint64_t graphicsDomainIdentity_ = 0;
	uint64_t deviceEpoch_ = 0;
	uint64_t value_ = 0;
};

/** Execution evidence for deciding when to retire app-owned native objects. */
enum class NativeUseState : uint8_t {
	Pending,
	Accepted,
	Completed,
	Discarded,
	Uncertain,
	TerminalCleanupAuthorized
};

/** Exact producer and submission associated with an observed receipt. */
struct NativeUseSnapshot {
	ViewportImageSource source{};
	uint64_t frameEpoch = 0;
	uint64_t submissionSerial = 0;
	NativeUseState state = NativeUseState::Pending;
	bool offscreen = false;

	/** Whether this use no longer blocks retirement. Check any other uses separately. */
	[[nodiscard]] constexpr bool retired() const noexcept {
		return state == NativeUseState::Completed || state == NativeUseState::Discarded ||
			   state == NativeUseState::TerminalCleanupAuthorized;
	}
};

/** Identity of a viewport generation detached by the Vulkan extension. */
class NativeRetirementReceipt {
public:
	NativeRetirementReceipt() noexcept = default;

private:
	friend class ::FlowUi::detail::renderer::VulkanNativeViewportUses;
	friend class ::FlowUi::detail::renderer::VulkanRendererService;
	constexpr NativeRetirementReceipt(ViewportImageSource source, uint64_t domain, uint64_t epoch) noexcept
		: source_(source), graphicsDomainIdentity_(domain), deviceEpoch_(epoch) {}
	ViewportImageSource source_{};
	uint64_t graphicsDomainIdentity_ = 0;
	uint64_t deviceEpoch_ = 0;
};

/** The application supplies this action and keeps its non-owning state argument alive. */
struct NativeCleanupAction {
	void* state = nullptr;
	Status (*release)(void*) noexcept = nullptr;
};

/** An app/device-scoped cleanup registration independent of any viewport or window. */
struct NativeCleanupRegistration {
	uint64_t graphicsDomainIdentity = 0;
	uint64_t deviceEpoch = 0;
	uint64_t value = 0;

	[[nodiscard]] constexpr bool operator==(const NativeCleanupRegistration&) const noexcept = default;
};

/** Retain the offered receipt during the owning-thread callback to observe its eventual outcome.
 * Call once per distinct receipt and release the observation after its last app-side use. */
[[nodiscard]] Status retainNativeUse(AppService& app, NativeUseReceipt receipt) noexcept;
/** Observe a retained receipt during the run or a certified cleanup callback. */
[[nodiscard]] Result<NativeUseSnapshot> pollNativeUse(const AppService& app, NativeUseReceipt receipt) noexcept;
/** Release the app's observation during the run or a certified cleanup callback. */
[[nodiscard]] Status releaseNativeUse(AppService& app, NativeUseReceipt receipt) noexcept;
/** Report whether all uses of the detached generation have retired, including during cleanup. */
[[nodiscard]] Result<bool> pollNativeRetirement(const AppService& app, NativeRetirementReceipt receipt) noexcept;
/** Register before creating child objects using borrowed device roots. The action runs while the
 * roots live, after exact quiescence or certified terminal disposal. */
[[nodiscard]] Result<NativeCleanupRegistration>
registerNativeCleanup(AppService& app, NativeCleanupAction action) noexcept;
/** Unregister after independently retiring and destroying all objects covered by the action. */
[[nodiscard]] Status unregisterNativeCleanup(AppService& app, NativeCleanupRegistration registration) noexcept;

} // namespace FlowUi::vulkan
