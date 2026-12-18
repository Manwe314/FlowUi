#pragma once

#include "FlowUi/Public/Contracts/renderer/ViewportTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorValue.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

namespace FlowUi {
class AppService;
namespace detail::renderer {
class VulkanNativeViewportUses;
class VulkanRendererService;
}
}

namespace FlowUi::vulkan {

/** @addtogroup flowui_viewport_manager
 * @{
 */

/**
 * @brief Identifies one native attempt offered during preparation or recording.
 *
 * Copying a receipt preserves its identity. Call retainNativeUse() in the callback
 * to observe execution later with pollNativeUse().
 */
class NativeUseReceipt {
public:
	/** @brief Construct an invalid receipt. */
	NativeUseReceipt() noexcept = default;
	/** @brief Test for a nonzero domain, device epoch and attempt identity. */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return graphicsDomainIdentity_ != 0 && deviceEpoch_ != 0 && value_ != 0;
	}
	/** @brief Compare both the device generation and the exact attempt. */
	[[nodiscard]] constexpr bool operator==(const NativeUseReceipt&) const noexcept = default;

private:
	friend class ::FlowUi::detail::renderer::VulkanNativeViewportUses;
	constexpr NativeUseReceipt(uint64_t domain, uint64_t epoch, uint64_t identity) noexcept
		: graphicsDomainIdentity_(domain), deviceEpoch_(epoch), value_(identity) {}
	uint64_t graphicsDomainIdentity_ = 0;
	uint64_t deviceEpoch_ = 0;
	uint64_t value_ = 0;
};

/**
 * @brief Execution evidence for one use of application-owned native objects.
 *
 * Pending, Accepted and Uncertain still block retirement. Before reclaiming an
 * object, check NativeUseSnapshot::retired() for every use that can reference it.
 */
enum class NativeUseState : uint8_t {
	Pending, /**< Reserved attempt with no submission decision. */
	Accepted, /**< Submission accepted and awaiting completion. */
	Completed, /**< Completion confirmed for this submission. */
	Discarded, /**< The attempt can no longer reach the queue. */
	Uncertain, /**< The provider cannot exclude execution. Keep resources live. */
	TerminalCleanupAuthorized /**< The provider certified disposal during terminal cleanup. */
};

/** @brief Exact producer and submission associated with an observed receipt. */
struct NativeUseSnapshot {
	ViewportImageSource source{}; /**< Producer generation, storage domain and window. */
	uint64_t frameEpoch = 0; /**< Frame attempt that offered the receipt. */
	uint64_t submissionSerial = 0; /**< Associated submission serial, zero until one is assigned. */
	NativeUseState state = NativeUseState::Pending; /**< Latest evidence for this use. */
	bool offscreen = false; /**< True for an offscreen job. */

	/** @brief Whether this use no longer blocks retirement. Check any other uses separately. */
	[[nodiscard]] constexpr bool retired() const noexcept {
		return state == NativeUseState::Completed || state == NativeUseState::Discarded ||
			   state == NativeUseState::TerminalCleanupAuthorized;
	}
};

/** @brief Identity of a viewport generation detached by the Vulkan extension. */
class NativeRetirementReceipt {
public:
	/** @brief Construct an empty receipt. Poll only receipts returned by detachNativeViewport(). */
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

/**
 * @brief Application cleanup called while the borrowed device roots still exist.
 *
 * Keep the state alive through successful cleanup or unregistration. Actions run in
 * reverse registration order. A failure leaves the action registered for retry.
 */
struct NativeCleanupAction {
	void* state = nullptr; /**< Borrowed argument, nullable if the release callback permits it. */
	/** @brief Required nonthrowing callback. Return success once the covered objects are released. */
	Status (*release)(void*) noexcept = nullptr;
};

/** @brief An app/device-scoped cleanup registration independent of any viewport or window. */
struct NativeCleanupRegistration {
	uint64_t graphicsDomainIdentity = 0; /**< Graphics domain owning the action. */
	uint64_t deviceEpoch = 0; /**< Device generation whose roots must stay live. */
	uint64_t value = 0; /**< Nonzero registration identity used for unregistration. */

	/** @brief Compare registration identity, domain and device epoch. */
	[[nodiscard]] constexpr bool operator==(const NativeCleanupRegistration&) const noexcept = default;
};

/**
 * @brief Retain the offered receipt once in its owning-thread callback.
 * A duplicate retain fails. Release the observation after its last application use.
 */
[[nodiscard]] Status retainNativeUse(AppService& app, NativeUseReceipt receipt) noexcept;
/**
 * @brief Observe a retained receipt during the run or a certified cleanup callback.
 * A pending use is a successful observation. Unknown or unretained receipts fail.
 */
[[nodiscard]] Result<NativeUseSnapshot> pollNativeUse(const AppService& app, NativeUseReceipt receipt) noexcept;
/**
 * @brief Drop a retained observation during the run or a certified cleanup callback.
 * Releasing the observation neither cancels execution nor authorizes resource reuse.
 */
[[nodiscard]] Status releaseNativeUse(AppService& app, NativeUseReceipt receipt) noexcept;
/**
 * @brief Check every use of a detached producer generation, including during cleanup.
 * @return True once all have retired. False means at least one use still blocks retirement.
 */
[[nodiscard]] Result<bool> pollNativeRetirement(const AppService& app, NativeRetirementReceipt receipt) noexcept;
/**
 * @brief Register cleanup before creating child objects from borrowed device roots.
 *
 * The action runs while the roots live, after exact quiescence or certified terminal
 * disposal. Keep its state alive until successful release or explicit unregistration.
 */
[[nodiscard]] Result<NativeCleanupRegistration>
registerNativeCleanup(AppService& app, NativeCleanupAction action) noexcept;
/** @brief Unregister after independently retiring and destroying all objects covered by the action. */
[[nodiscard]] Status unregisterNativeCleanup(AppService& app, NativeCleanupRegistration registration) noexcept;

/** @} */
} // namespace FlowUi::vulkan
