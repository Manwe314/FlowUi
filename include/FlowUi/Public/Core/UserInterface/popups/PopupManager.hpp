#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#include <cstdint>

#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorPolicy.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Runtime/input/InputTypes.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/UserInterface/popups/PopupTypes.hpp"

namespace FlowUi {

class UiManager;
struct FrameInput;
namespace detail::storage {
class StorageBinding;
}
namespace detail::manager_storage { struct PopupManagerState; }
namespace devSystems { class MemorySampleSink; }

/**
 * @ingroup flowui_popup_manager
 * @brief Manage popup placement, stacking and dismissal for one window.
 *
 * Borrow this manager directly from the build callback with @c ui.popups().
 * Check each request() result, including when frameStatus() is successful.
 * A direct operation that throws latches frame failure. Propagate failures
 * to the managed callback boundary and stop building. The runtime cancels
 * the frame and rolls back popup placement, dismissal and consumption.
 * Changes to application state survive cancellation.
 */
class PopupManager {
public:
	/**
	 * @brief Inspect the first failure latched by this window's popup manager.
	 *
	 * UiManager::frameStatus() checks UI and field failures first. A rejected
	 * request can return an error directly, so check that result separately.
	 *
	 * @code{.cpp}
	 * auto result = manager.frameStatus();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 */
	[[nodiscard]] Status frameStatus() const noexcept {
		return frameError_ ? Status{unexpectedError(frameError_)} : Status{};
	}
	/**
	 * @brief Resolve a floating configuration for an open popup during the current build.
	 *
	 * Request each ID once. By default, duplicate submissions report a diagnostic
	 * and return the first frame. RejectDuplicate returns PopupDuplicateSubmission.
	 * A missing anchor can hide the popup, defer it or select the viewport according
	 * to PopupMissingAnchorPolicy. Skipping discards the previous measurement.
	 *
	 * Placement uses the last measured size, then a valid expectedSize. With neither,
	 * the default first frame measures the popup while hidden. Overflow adjustment
	 * runs before return when both size and anchor geometry are known. Emit the
	 * floating root with the popup's ID and returned configuration whenever visible
	 * or measureOnly is set. Layout then supplies the measurement for later builds.
	 *
	 * @return A visible, measuring or hidden PopupFrame on success. A zero ID in
	 * an active build gives an empty frame. An inactive build, a rejected duplicate
	 * or an operational failure returns an error.
	 *
	 * @code{.cpp}
	 * FlowUi::PopupRequest request{};
	 * request.anchor = FlowUi::PopupAnchor::parent();
	 * request.expectedSize = Clay_Dimensions{240.0f, 160.0f};
	 * auto result = manager.request(popupId, request);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto popup = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<PopupFrame> request(FlowElementID popupId, const PopupRequest& request) noexcept;
	/**
	 * @brief Request a popup by global element ID in this window.
	 * @copydetails PopupManager::request(FlowElementID, const PopupRequest&)
	 */
	[[nodiscard]] Result<PopupFrame> request(GlobalFlowID popupId, const PopupRequest& request) noexcept;
	/**
	 * @brief Request a popup by semantic part ID in this window.
	 * @copydetails PopupManager::request(FlowElementID, const PopupRequest&)
	 */
	[[nodiscard]] Result<PopupFrame> request(FlowElementPartID popupId, const PopupRequest& request) noexcept;

	/**
	 * @brief Dismiss the popup and record a consumable notification.
	 *
	 * A submitted popup becomes hidden. During a build the change commits with
	 * the frame. Outside a build the change takes effect immediately. Zero IDs
	 * are ignored.
	 *
	 * @throws FlowUiException on library failure. Allocation failures propagate.
	 *
	 * @code{.cpp}
	 * manager.dismiss(popupId);
	 * @endcode
	 */
	void dismiss(FlowElementID popupId);
	/**
	 * @brief Dismiss a popup by global element ID in this window.
	 * @copydetails PopupManager::dismiss(FlowElementID)
	 */
	void dismiss(GlobalFlowID popupId);
	/**
	 * @brief Dismiss a popup by semantic part ID in this window.
	 * @copydetails PopupManager::dismiss(FlowElementID)
	 */
	void dismiss(FlowElementPartID popupId);

	/**
	 * @brief Consume a pending dismissal, subject to rollback if the build fails.
	 *
	 * @return true once per notification or false for zero, unknown or already
	 * consumed IDs. A false result is an ordinary outcome.
	 * @throws FlowUiException on library failure. Allocation failures propagate.
	 *
	 * @code{.cpp}
	 * const bool dismissed = manager.consumeDismissed(popupId);
	 * @endcode
	 */
	[[nodiscard]] bool consumeDismissed(FlowElementID popupId);
	/**
	 * @brief Consume a dismissal by global element ID in this window.
	 * @copydetails PopupManager::consumeDismissed(FlowElementID)
	 */
	[[nodiscard]] bool consumeDismissed(GlobalFlowID popupId);
	/**
	 * @brief Consume a dismissal by semantic part ID in this window.
	 * @copydetails PopupManager::consumeDismissed(FlowElementID)
	 */
	[[nodiscard]] bool consumeDismissed(FlowElementPartID popupId);

#if FLOWUI_CONFIG_DEV_MODE
	/**
	 * @brief In developer builds, check the last committed popup stack.
	 * @return true if any popup was visible and remains undismissed.
	 * Missing or unavailable manager state returns false.
	 */
	[[nodiscard]] bool has_open_popups() const noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Append observation-only development memory accounting to the borrowed sink. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
#endif
private:
	mutable FlowUiError frameError_{};
	friend class UiManager;

	void init(detail::storage::StorageBinding& storage, WindowId window, const ErrorPolicy& policy);
	void destroy() noexcept;
	void beginFrame(
		const FrameInput& currentInput,
		const FrameInput& previousInput,
		float viewportWidth,
		float viewportHeight,
		const Clay_Vector2* pressPosition);
	void suspendInteraction() noexcept;
	void endFrame();
	void cancelFrame() noexcept;
	[[nodiscard]] bool suppressesAllPrimaryPointerInput() const;
	[[nodiscard]] uint32_t suppressedAnchorClayId() const;

	[[nodiscard]] Result<PopupFrame> requestImpl(uint64_t popupKey, const PopupRequest& request);
	void dismissImpl(uint64_t popupKey);
	[[nodiscard]] bool consumeDismissedImpl(uint64_t popupKey);

	[[nodiscard]] detail::manager_storage::PopupManagerState& state();
	[[nodiscard]] const detail::manager_storage::PopupManagerState& state() const;

	detail::storage::StorageBinding* storage_ = nullptr;
	WindowId window_ = InvalidWindowId;
	uint64_t stateHandle_ = 0;
	PopupDuplicatePolicy duplicatePolicy_ = PopupDuplicatePolicy::FirstSubmissionWins;
	PopupMissingAnchorPolicy missingAnchorPolicy_ = PopupMissingAnchorPolicy::SkipPopup;
	PopupCapacityPolicy capacityPolicy_ = PopupCapacityPolicy::ClampLayer;
};

} // namespace FlowUi
