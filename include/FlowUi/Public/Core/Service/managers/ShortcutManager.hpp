#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include "FlowUi/Public/Core/BootStrap/configuration/ShortcutManagerConfig.hpp"
#include "FlowUi/Public/Contracts/input/Key.hpp"

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"

#include <cstdint>
#include <clay.h>

#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include "FlowUi/Public/Core/Service/managers/types/ShortcutTypes.hpp"

namespace FlowUi {

class UiManager;
namespace detail::storage {
class StorageBinding;
}
namespace detail::manager_storage { struct ShortcutManagerState; }
namespace devSystems { class MemorySampleSink; }

/** @addtogroup flowui_shortcut_manager
 * @{
 */

/**
 * @brief Registers and dispatches keyboard shortcuts.
 *
 * ShortcutManager stores keyboard chords and evaluates them once per FlowUi
 * frame from the current and previous FrameInput. Matching shortcuts are
 * filtered by ShortcutScope, then invoked in priority order. A callback that
 * returns true handles the chord and stops later callbacks for that same match.
 *
 * Register once for each window during setup. In a builder, ui.shortcuts()
 * gives a direct reference. Avoid adding the same registration every frame.
 * The manager retains the callback. Any referenced state must outlive the
 * registration and any dispatch already using it.
 *
 * ShortcutManagerConfig installs selected text editing commands. Bind application
 * undo and redo explicitly. Window operations require a separate opt-in.
 * @code{.cpp}
 * auto access = app.shortcuts(app.mainWindowId());
 * if (!access)
 *     return FlowUi::unexpectedError(access.error());
 * auto& shortcuts = access->get();
 * @endcode
 *
 * @see @ref md_docs_2tutorials_2input__fields__and__shortcuts "Input Fields and Shortcuts"
 */
class ShortcutManager {
public:
	/** @brief Register a callback under a unique window-local shortcut name.
	 * Use ResourceDomain::Auto or Shortcut and omit the window or specify this window.
	 * Both named overloads share the same namespace. Duplicate names fail with
	 * ShortcutInvalid. A successful registration returns a nonzero ShortcutId. */
	[[nodiscard]] Result<ShortcutId> registerShortcut(ResourceKey key, const ShortcutChord& chord,
													  ShortcutScope scope, int32_t priority,
													  ShortcutCallback callback) noexcept;
	/** @brief Register a unique window-local name for a retained AppActionCall.
	 * Dispatch resolves the current binding, so the shortcut follows rebinds.
	 * @code{.cpp}
	 * const FlowUi::ShortcutChord chord{.key = FlowUi::keyCode(FlowUi::Key::S), .ctrl = true};
	 * auto result = manager.registerShortcut("editor/save", chord,
	 *     FlowUi::ShortcutScope::Global, 100, action);
	 * if (!result)
	 *     throw FlowUi::FlowUiException(result.error());
	 * @endcode
	 */
	[[nodiscard]] Result<ShortcutId>
	registerShortcut(ResourceKey key, const ShortcutChord& chord, ShortcutScope scope,
					 int32_t priority, AppActionCall action,
					 ShortcutHandling handling = ShortcutHandling::Consume) noexcept;
	/** @brief Remove this window's registration by name.
	 * @return True if removed, false if absent. Invalid selectors and manager
	 * failures are errors. An active callback may still finish. */
	[[nodiscard]] Result<bool> unregisterShortcut(ResourceKey key) noexcept;
	/** @brief Look up the current window-local registration without changing it.
	 * @return The nonzero registration ID or zero for an absent name. A failed
	 * result indicates invalid scope, key or manager access.
	 * @code{.cpp}
	 * auto found = manager.findShortcut("editor/save");
	 * if (!found)
	 *     throw FlowUi::FlowUiException(found.error());
	 * const bool registered = *found != 0;
	 * @endcode
	 */
	[[nodiscard]] Result<ShortcutId> findShortcut(ResourceKey key) const noexcept;

	/**
	 * @brief Register a keyboard chord and return its window-local registration ID.
	 *
	 * Match modifiers exactly. Dispatch checks FocusedInput, FocusedElement and
	 * Global in that order. Within a scope, higher priority wins, with ties broken
	 * by registration order. Returning true consumes the match. Exceptions reach
	 * the frame boundary during dispatch. The example uses a process-lifetime flag.
	 *
	 * @return Success contains a nonzero ShortcutId; invalid manager/chord/callback/action or allocation failures are errors.
	 *
	 * @code{.cpp}
	 * const FlowUi::ShortcutChord chord{.key = FlowUi::keyCode(FlowUi::Key::S), .ctrl = true};
	 * static bool saveRequested = false;
	 * FlowUi::ShortcutCallback callback = [](const FlowUi::ShortcutContext&) {
	 *     saveRequested = true;
	 *     return true;
	 * };
	 * auto result = manager.registerShortcut(chord, FlowUi::ShortcutScope::Global, 100, std::move(callback));
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto shortcutId = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<ShortcutId> registerShortcut(const ShortcutChord& chord,
													  ShortcutScope scope, int32_t priority,
													  ShortcutCallback callback) noexcept;

	/**
	 * @brief Register a retained semantic app action for a keyboard chord.
	 *
	 * Dispatch skips disabled and unbound actions. Consume stops further matches
	 * after invocation. PassThrough lets them proceed. Resources follow the lifetime
	 * rules of AppActions::bind(). Matching order is shared with callback shortcuts.
	 *
	 * @return Success contains a nonzero ShortcutId; invalid manager/chord/callback/action or allocation failures are errors.
	 *
	 * @code{.cpp}
	 * const FlowUi::ShortcutChord chord{.key = FlowUi::keyCode(FlowUi::Key::S), .ctrl = true};
	 * auto result = manager.registerShortcut(chord, FlowUi::ShortcutScope::Global, 100, action, FlowUi::ShortcutHandling::Consume);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto shortcutId = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<ShortcutId>
	registerShortcut(const ShortcutChord& chord, ShortcutScope scope, int32_t priority,
					 AppActionCall action, ShortcutHandling handling = ShortcutHandling::Consume) noexcept;

	/**
	 * @brief Remove a shortcut registration.
	 *
	 * A callback can unregister itself. Dispatch releases the callback's captures
	 * once it no longer needs the registration.
	 *
	 * @return Success contains true if removed or false for zero/unknown IDs.
	 *
	 * @code{.cpp}
	 * auto result = manager.unregisterShortcut(shortcutId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto removed = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<bool> unregisterShortcut(ShortcutId id) noexcept;

	/**
	 * @brief Remove every shortcut and clear the focused-element marker.
	 *
	 * Stored callbacks/actions are released and the registration epoch advances; the monotonic ID counter is not reset. Discard IDs for cleared registrations.
	 *
	 * @return Success means the reset completed.
	 *
	 * @code{.cpp}
	 * auto result = manager.clear();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 */
	[[nodiscard]] Status clear() noexcept;

	/**
	 * @brief Set the lightweight Clay focus marker used by FocusedElement shortcuts.
	 *
	 * This does not assign input-field focus or decide when your application considers an element focused.
	 *
	 * @return Success means the marker was stored; a zero element ID represents no focused element.
	 *
	 * @code{.cpp}
	 * auto result = manager.setFocusedElement(elementId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 */
	[[nodiscard]] Status setFocusedElement(Clay_ElementId elementId) noexcept;

	/**
	 * @brief Clear the Clay focus marker.
	 *
	 * Input-field focus is independent.
	 *
	 * @return Success means FocusedElement registrations are ineligible until a nonzero marker is set.
	 *
	 * @code{.cpp}
	 * auto result = manager.clearFocusedElement();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 */
	[[nodiscard]] Status clearFocusedElement() noexcept;

	/**
	 * @brief Read the current lightweight Clay focus marker.
	 *
	 * The returned ID is a value, not a borrowed element pointer.
	 *
	 * @return Success contains the tracked Clay_ElementId; id == 0 means no marker, not an error.
	 *
	 * @code{.cpp}
	 * auto result = manager.focusedElement();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto focusedElement = *result;
	 * @endcode
	 */
	[[nodiscard]] Result<Clay_ElementId> focusedElement() const noexcept;

#if FLOWUI_CONFIG_DEV_MODE
	/** @brief Callable-free development observation, preserving window registration identity. */
	struct DevShortcutView {
		/** @brief Registered key, modifiers, and trigger transition. */
		ShortcutChord chord{};
		/** @brief Semantic action identity; zero for callback registrations. */
		ResourceKey action{};
		uint64_t epoch = 0, /**< Registration generation. Clearing the manager advances it. */
			order = 0; /**< Insertion order used to break equal-scope, equal-priority ties. */
		/** @brief Window-local registration ID; zero is invalid. */
		ShortcutId id = 0;
		/** @brief Higher values dispatch earlier within the same scope. */
		int32_t priority = 0;
		/** @brief Focus condition required by this registration. */
		ShortcutScope scope = ShortcutScope::Global;
		/** @brief Consumption behavior for successful semantic action invocation. */
		ShortcutHandling handling = ShortcutHandling::Consume;
		/** @brief Whether this registration holds a user callback rather than an app action. */
		bool callback = false;
	};
	/** @brief Synchronous observation callback; return false to stop visitation. Arguments are borrowed for the call. */
	using DevShortcutVisitor = bool (*)(void*, const DevShortcutView&);
	/**
	 * @brief Observe development catalogue entries without invoking application operations.
	 *
	 * Available with FLOWUI_CONFIG_DEV_MODE. The example counts live shortcut registrations.
	 * Copy any needed values during the callback. Keep the catalogue unchanged
	 * throughout the visit. Visitor exceptions become errors and earlier callback
	 * effects remain visible.
	 *
	 * @return True after a complete visit, including an empty catalogue. False
	 * indicates early stop, a null visitor or a detached manager. Check for failure
	 * before reading this flag.
	 *
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * std::size_t count = 0;
	 * auto result = manager.visitDevShortcuts(&count,
	 *     [](void* target, const FlowUi::ShortcutManager::DevShortcutView& shortcut) {
	 *         auto& observedCount = *static_cast<std::size_t*>(target);
	 *         if (shortcut.id != 0) {
	 *             ++observedCount;
	 *         }
	 *         return true;
	 *     });
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const bool completed = *result;
	 * #endif
	 * @endcode
	 */
	[[nodiscard]] Result<bool> visitDevShortcuts(void* target, DevShortcutVisitor visitor) const noexcept;
	/** @brief Pure dispatcher chord/scope matching, without input injection or callback execution. */
	[[nodiscard]] static bool devMatches(const DevShortcutView& candidate, const ShortcutChord& chord,
		bool focused_input, bool focused_element) noexcept;
	/** @brief Pure dispatcher precedence over copied registration metadata. */
	[[nodiscard]] static bool devPrecedes(const DevShortcutView& left, const DevShortcutView& right) noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Append observation-only memory accounting to sink without transferring storage ownership. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
#endif
private:
	friend class UiManager;
	[[nodiscard]] Result<ShortcutId>
	registerShortcutImpl(ResourceKey key, bool named, const ShortcutChord& chord,
						 ShortcutScope scope, int32_t priority, ShortcutCallback callback,
						 AppActionCall action, ShortcutHandling handling) noexcept;

	void init(detail::storage::StorageBinding& storage, WindowId window);
	[[nodiscard]] Status installDefaultTextShortcuts(const DefaultTextShortcutConfig& config);
	void destroy() noexcept;
	// Dispatch shortcuts for the current frame.
	void beginFrame(UiManager& ui, const FrameInput& currentInput, const FrameInput& previousInput);

	detail::manager_storage::ShortcutManagerState& state();
	const detail::manager_storage::ShortcutManagerState& state() const;

	detail::storage::StorageBinding* storage_ = nullptr;
	WindowId window_ = InvalidWindowId;
	uint64_t stateHandle_ = 0;
};

/** @} */

} // namespace FlowUi
