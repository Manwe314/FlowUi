#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include <clay.h>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <source_location>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/AppConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/DevToolsConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/UiConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorCodeTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorSites.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorValue.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Exception.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/Service/managers/types/FontTypes.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include "FlowUi/Private/Core/UserInterface/elementSystem/ElementInstanceKey.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devTooling/override/DevOverrideEngine.hpp"
#include "devSystems/devTooling/tree/DevTreeCapture.hpp"
#include "devSystems/devTooling/schema/DevSchemaRegistry.hpp"
#endif
#include "FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp"
#include "FlowUi/Public/Core/UserInterface/popups/PopupManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ShortcutManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ThemeManager.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include "FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp"
#include "FlowUi/Public/Contracts/elementSystem/ElementContexts.hpp"
#include "FlowUi/Public/Core/Runtime/input/InputTypes.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Core/UserInterface/elementSystem/FlowUiElementBridge.hpp"
#endif

namespace FlowUi {
namespace devSystems { class MemorySampleSink; }

#if FLOWUI_CONFIG_DEV_MODE
namespace devSystems {
class DevTimingRecorder;
namespace interface_elements {
class DevTimelineController;
class DevMemoryHistoryController;
}
} // namespace devSystems
#endif

struct AppWindow;

namespace detail {
namespace input {
class InputState;
}
class AppRuntime;
}
class ElementManager;
class ActionManager;
class ImageManager;
class IconManager;
template <FlowElement Element>
class ElementBuilder;
struct FlowUiTheme;
struct FontManager;
namespace detail::platform {
class WindowPlatformServices;
}
namespace detail::storage {
class StorageBinding;
struct FrameToken;
} // namespace detail::storage
namespace detail::manager_storage { struct UiManagerState; struct FontFrameView; }

/** @addtogroup flowui_ui_manager
 * @{
 */

/**
 * @brief Build a window's UI and access its frame data and services.
 *
 * FlowUi::run passes a borrowed UiManager to the window's build callback.
 * Use it to create elements, supply Clay strings and images, inspect input
 * and the preceding interaction snapshot, or borrow this window's managers.
 * Keep the manager and frame data within the active build.
 *
 * The runtime manages frame boundaries. If construction fails, stop building
 * and let the exception propagate or return the failed Status. The runtime
 * checks frameStatus() and cancels failed frames. Application mutations made
 * by hooks or actions survive cancellation.
 *
 * @code{.cpp}
 * const auto build = [](FlowUi::AppService&, FlowUi::UiManager& ui) {
 *     ui.createElement(FlowUi::kButton, FlowUi::LocalElementName{"save"})
 *         .setParameters(FlowUi::ButtonParameters{.label = "Save"})
 *         .draw();
 * };
 * auto outcome = FlowUi::run(FlowUi::AppConfig{}, build);
 * @endcode
 *
 * @see @ref md_docs_2concepts_2mental__model "Core Mental Model"
 * @see @ref md_docs_2concepts_2element__system "Element System"
 * @see @ref md_docs_2tutorials_2custom__elements "Custom Elements"
 */
class UiManager {
public:
	/**
	 * @brief Inspect errors latched during the current window build.
	 *
	 * The first UI error takes precedence, followed by the field manager's
	 * failure and then the popup manager's failure. Later successes do not clear
	 * an error. A builder returning Status can propagate this result directly.
	 *
	 * @code{.cpp}
	 * auto result = ui.frameStatus();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 */
	[[nodiscard]] Status frameStatus() const noexcept {
		if (frameError_) return unexpectedError(frameError_);
		if (const auto status = inputFieldManager_.frameStatus(); !status) return status;
		return popupManager_.frameStatus();
	}
	/**
	 * @brief Preserve the first UI failure for the runtime's frame check.
	 * Later calls leave that error intact.
	 */
	void recordFrameError(FlowUiError error) const noexcept {
		if (!frameError_) frameError_ = error;
	}
	/**
	 * @brief Copy text into current-frame storage and return a Clay_String borrowing that storage.
	 *
	 * @par Example
	 * @code{.cpp}
	 * const std::string_view text = "Save";
	 * const Clay_String clayText = ui.toClayString(text);
	 * @endcode
	 *
	 * @throws FlowUiException on library failure. Other exceptions propagate unchanged.
	 * The failure is visible through frameStatus().
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] Clay_String toClayString(std::string_view s);



	/**
	 * @brief Copy a texture reference into frame storage for a Clay image.
	 *
	 * @return A pointer valid only for this frame.
	 * @throws FlowUiException on library failure. Exceptions latch a frame error.
	 *
	 * @code{.cpp}
	 * Clay_ImageElementConfig image{};
	 * image.imageData = ui.imageData(texture);
	 * @endcode
	 */
	[[nodiscard]] TextureRef* imageData(TextureRef textureRef);

	/**
	 * @brief Declare a typed viewport image without supplying its payload.
	 *
	 * Use a nonzero occurrence ID matching the Clay image in this window. Supply
	 * any required producer input separately via supplyPayload() or another
	 * occurrence in this build. Success declares the image for planning. It
	 * does not guarantee rendering.
	 *
	 * @return A frame-local texture pointer or a failure also latched in frameStatus().
	 *
	 * @code{.cpp}
	 * auto result = ui.imageData(handle, occurrence);
	 * if (!result) throw FlowUi::FlowUiException(result.error());
	 * Clay_ImageElementConfig image{};
	 * image.imageData = *result;
	 * @endcode
	 */
	template <typename Payload>
	[[nodiscard]] Result<TextureRef*> imageData(CommonViewportHandle<Payload> handle,
		Clay_ElementId occurrence, ViewportPresentation presentation = {}) noexcept {
		return typedViewportImageData(handle.imageSource(), typeid(Payload), {},
									  occurrence.id, presentation);
	}

	/**
	 * @brief Declare a typed viewport image and offer input for its producer.
	 *
	 * Use the image's nonzero Clay occurrence ID in the active window build.
	 * The first supplied payload for this producer in the frame wins. The manager
	 * copies or moves that value. Keep any borrowed members valid through use.
	 * Later declarations can share the input without resupplying it.
	 *
	 * @return A frame-local texture pointer or a failure also latched in frameStatus().
	 *
	 * @code{.cpp}
	 * auto result = ui.imageData(handle, payload, occurrence);
	 * if (!result) throw FlowUi::FlowUiException(result.error());
	 * Clay_ImageElementConfig image{};
	 * image.imageData = *result;
	 * @endcode
	 */
	template <typename Payload, typename Source>
		requires std::same_as<Payload, std::remove_cvref_t<Source>> &&
				 std::constructible_from<Payload, Source&&>
	[[nodiscard]] Result<TextureRef*> imageData(CommonViewportHandle<Payload> handle,
		Source&& payload, Clay_ElementId occurrence, ViewportPresentation presentation = {}) noexcept {
		return typedViewportImageData(handle.imageSource(), typeid(Payload),
			detail::renderer::viewportPayloadSource<Payload>(std::forward<Source>(payload)),
			occurrence.id, presentation);
	}

	/**
	 * @brief Offer producer input without declaring a Clay image occurrence.
	 *
	 * The first input supplied during the active build, including one offered
	 * via imageData(), is copied or moved into frame storage. Subsequent offers
	 * leave it unchanged. Keep borrowed payload members valid through use.
	 *
	 * @return Declaration status. Failure is also latched in frameStatus().
	 *
	 * @code{.cpp}
	 * auto status = ui.supplyPayload(handle, payload);
	 * if (!status) throw FlowUi::FlowUiException(status.error());
	 * @endcode
	 */
	template <typename Payload, typename Source>
		requires std::same_as<Payload, std::remove_cvref_t<Source>> &&
				 std::constructible_from<Payload, Source&&>
	[[nodiscard]] Status supplyPayload(CommonViewportHandle<Payload> handle, Source&& payload) noexcept {
		return supplyViewportPayload(handle.imageSource(), typeid(Payload),
									 detail::renderer::viewportPayloadSource<Payload>(std::forward<Source>(payload)));
	}

	/**
	 * @brief Return a growing-width input declaration sized to the resolved font metrics.
	 *
	 * @throws FlowUiException on library failure. Exceptions latch a frame error.
	 *
	 * @code{.cpp}
	 * const Clay_ElementDeclaration content = ui.inputContentElement(textConfig);
	 * @endcode
	 */
	[[nodiscard]] Clay_ElementDeclaration
	inputContentElement(const Clay_TextElementConfig& textConfig) const;

	/**
	 * @brief Copy the supplied string identity into current-frame storage and return its Clay
	 * string ID.
	 *
	 * @par Example
	 * @code{.cpp}
	 * const std::string_view name = "toolbar/save";
	 * const Clay_ElementId clayId = ui.toClaySID(name);
	 * @endcode
	 *
	 * @throws FlowUiException on library failure. Other exceptions propagate unchanged.
	 * The failure is visible through frameStatus().
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] Clay_ElementId toClaySID(std::string_view s);



	/**
	 * @brief Convert a resolved local FlowElementID into a Clay ID for this window.
	 *
	 * @throws FlowUiException on library failure. Exceptions latch a frame error.
	 *
	 * @code{.cpp}
	 * const Clay_ElementId clayId = ui.toClayEID(id);
	 * @endcode
	 */
	[[nodiscard]] Clay_ElementId toClayEID(FlowElementID id);
	/**
	 * @brief Convert a global identity into a Clay ID for this window.
	 * @copydetails UiManager::toClayEID(FlowElementID)
	 */
	[[nodiscard]] Clay_ElementId toClayEID(GlobalFlowID id);
	/**
	 * @brief Convert a semantic part identity into a Clay ID for this window.
	 * @copydetails UiManager::toClayEID(FlowElementID)
	 */
	[[nodiscard]] Clay_ElementId toClayEID(FlowElementPartID id);

	/**
	 * @brief Resolve a local name under the current parent and create a typed builder.
	 *
	 * Use the builder only during this active frame. It owns the parameter
	 * draft and captures the parent for later name changes. Views, pointers and
	 * referenced models remain borrowed through rendering. The definition tag
	 * selects the element type and is never retained.
	 *
	 * @throws FlowUiException on validation failure. Parameter construction
	 * exceptions propagate unchanged. The frame latches the failure. Stop
	 * building and propagate it to the managed callback boundary.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * ui.createElement(counter, "counter")
	 *     .setParameters({.width = 160.0f})
	 *     .draw();
	 * @endcode
	 */
	template <FlowElement Element>
	[[nodiscard]] ElementBuilder<Element>
	createElement(const Element&, LocalElementName localName
#if FLOWUI_CONFIG_DEV_MODE
				  ,
				  std::source_location sourceLocation = std::source_location::current()
#endif
	) try {
		return detail::requireApiValue(createElementBuilder<Element>(
			[&](FlowElementID parentId) {
				return resolveLocalElementID(parentId, Element::definitionId, localName);
			}
#if FLOWUI_CONFIG_DEV_MODE
			, sourceLocation
#endif
		));
	} catch (...) {
		recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
		throw;
	}

	/**
	 * @brief Resolve a runtime name under the current parent and create a typed builder.
	 *
	 * @overload
	 * In developer builds keep the spelling alive through name resolution.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * ui.createElement(counter, FlowUi::RuntimeName("counter"))
	 *     .setParameters({.width = 160.0f})
	 *     .draw();
	 * @endcode
	 */
	template <FlowElement Element>
	[[nodiscard]] ElementBuilder<Element>
	createElement(const Element&, RuntimeElementName localName
#if FLOWUI_CONFIG_DEV_MODE
				  ,
				  std::source_location sourceLocation = std::source_location::current()
#endif
	) try {
		return detail::requireApiValue(createElementBuilder<Element>(
			[&](FlowElementID parentId) {
				return resolveLocalElementID(parentId, Element::definitionId, localName);
			}
#if FLOWUI_CONFIG_DEV_MODE
			, sourceLocation
#endif
		));
	} catch (...) {
		recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
		throw;
	}

	/**
	 * @brief Create a builder with an indexed or keyed name under the current parent.
	 *
	 * @overload
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * ui.createElement(counter, FlowUi::Indexed("counter", 0))
	 *     .setParameters({.width = 160.0f})
	 *     .draw();
	 * @endcode
	 */
	template <FlowElement Element>
	[[nodiscard]] ElementBuilder<Element>
	createElement(const Element&, IndexedElementName indexedName
#if FLOWUI_CONFIG_DEV_MODE
				  ,
				  std::source_location sourceLocation = std::source_location::current()
#endif
	) try {
		return detail::requireApiValue(createElementBuilder<Element>(
			[&](FlowElementID parentId) {
				return resolveIndexedElementID(parentId, Element::definitionId, indexedName);
			}
#if FLOWUI_CONFIG_DEV_MODE
			, sourceLocation
#endif
		));
	} catch (...) {
		recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
		throw;
	}

	/**
	 * @brief Derive the local name from the source location under the current parent.
	 *
	 * @overload
	 * Use explicit names to distinguish repeated calls at the same location.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * ui.createElement(counter, FlowUi::AutoID())
	 *     .setParameters({.width = 160.0f})
	 *     .draw();
	 * @endcode
	 */
	template <FlowElement Element>
	[[nodiscard]] ElementBuilder<Element>
	createElement(const Element&, AutoElementName automaticName = AutoID()
#if FLOWUI_CONFIG_DEV_MODE
									  ,
				  std::source_location sourceLocation = std::source_location::current()
#endif
	) try {
		return detail::requireApiValue(createElementBuilder<Element>(
			[&](FlowElementID parentId) {
				return resolveAutomaticElementID(parentId, Element::definitionId, automaticName);
			}
#if FLOWUI_CONFIG_DEV_MODE
			, sourceLocation, true
#endif
		));
	} catch (...) {
		recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
		throw;
	}

	/**
	 * @brief Create a builder at a nonzero global identity in this window.
	 *
	 * @overload
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * ui.createElement(counter, FlowUi::Global<counter>("toolbar/counter"))
	 *     .setParameters({.width = 160.0f})
	 *     .draw();
	 * @endcode
	 */
	template <FlowElement Element>
	[[nodiscard]] ElementBuilder<Element>
	createElement(const Element&, GlobalFlowID globalId
#if FLOWUI_CONFIG_DEV_MODE
				  ,
				  std::source_location sourceLocation = std::source_location::current()
#endif
	) try {
		return detail::requireApiValue(createElementBuilder<Element>(
			[&](FlowElementID) {
				if (!globalId)
					throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
				return normalizeGlobalElementID(globalId);
			}
#if FLOWUI_CONFIG_DEV_MODE
			, sourceLocation
#endif
		));
	} catch (...) {
		recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
		throw;
	}

	/**
	 * @brief Create a builder at a resolved nonzero FlowElementID without rehashing it.
	 *
	 * @overload
	 * The example uses a resolved FlowElementID named `localId`.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * ui.createElement(counter, localId)
	 *     .setParameters({.width = 160.0f})
	 *     .draw();
	 * @endcode
	 */
	template <FlowElement Element>
	[[nodiscard]] ElementBuilder<Element>
	createElement(const Element&, FlowElementID resolvedId
#if FLOWUI_CONFIG_DEV_MODE
				  ,
				  std::source_location sourceLocation = std::source_location::current()
#endif
	) try {
		return detail::requireApiValue(createElementBuilder<Element>(
			[&](FlowElementID) {
				if (!resolvedId)
					throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
				return resolvedId;
			}
#if FLOWUI_CONFIG_DEV_MODE
			, sourceLocation
#endif
		));
	} catch (...) {
		recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
		throw;
	}

	/**
	 * @brief Create a builder at a nonzero semantic part of a specific owner.
	 *
	 * @overload
	 * The example uses a FlowElementPartID named `partId`.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * ui.createElement(counter, partId)
	 *     .setParameters({.width = 160.0f})
	 *     .draw();
	 * @endcode
	 */
	template <FlowElement Element>
	[[nodiscard]] ElementBuilder<Element>
	createElement(const Element&, FlowElementPartID partId
#if FLOWUI_CONFIG_DEV_MODE
				  ,
				  std::source_location sourceLocation = std::source_location::current()
#endif
	) try {
		return detail::requireApiValue(createElementBuilder<Element>(
			[&](FlowElementID) {
				if (!partId)
					throw FlowUiException(makeError(ErrorCode::InvalidElementId, ErrorSite::UiManagerDefineElement));
				return normalizePartElementID(partId);
			}
#if FLOWUI_CONFIG_DEV_MODE
			, sourceLocation
#endif
		));
	} catch (...) {
		recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
		throw;
	}

	/**
	 * @brief Close the innermost root opened by ElementBuilder::construct().
	 *
	 * Call once for each successful construct() in a continuing build, after
	 * emitting its children. The call closes the Clay root, FlowUi identity scope
	 * and any developer capture. Propagate a failure to the managed build boundary.
	 *
	 * @throws FlowUiException on library failure.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" opens with the
	 * `Counter` definition and its `counter` instance.
	 * @code{.cpp}
	 * ui.createElement(counter, "panel").construct();
	 * ui.createElement(counter, "child").draw();
	 * ui.drawConstructed();
	 * @endcode
	 */
	void drawConstructed();

	/**
	 * @brief Set hover and primary responses for a raw Clay surface.
	 *
	 * @pre Call during the active build with a nonzero ID. The last override
	 * for the surface wins. The policy applies only to this build.
	 *
	 * Check frameStatus() in this frame for InvalidElementId on a zero ID,
	 * FrameNotReady outside a build, or a failure recording the declaration.
	 * This setter reports failures through the frame latch without throwing.
	 */
	void setPointerPolicy(Clay_ElementId id, PointerPolicy policy) noexcept;
	/**
	 * @brief Override the hit policy of a typed element root for this build.
	 * @copydetails UiManager::setPointerPolicy(Clay_ElementId, PointerPolicy)
	 */
	void setPointerPolicy(FlowElementID id, PointerPolicy policy) noexcept;
	/**
	 * @brief Set the hit policy of a semantic part for this build.
	 * @copydetails UiManager::setPointerPolicy(Clay_ElementId, PointerPolicy)
	 */
	void setPointerPolicy(FlowElementPartID id, PointerPolicy policy) noexcept;
	/**
	 * @brief Set the hit policy of a globally named surface in this window.
	 * @copydetails UiManager::setPointerPolicy(Clay_ElementId, PointerPolicy)
	 */
	void setPointerPolicy(GlobalFlowID id, PointerPolicy policy) noexcept;

	/** @brief Borrow the previous completed interaction snapshot used by pointer hooks. */
	[[nodiscard]] const InteractionSnapshot& getPreviousFramesInteraction() const noexcept;
	/** @brief Borrow the current input in scaled layout coordinates. Copy it to retain a snapshot. */
	[[nodiscard]] const FrameInput& getCurrentFrameInput() const noexcept;

	/**
	 * @brief Borrow the previous layout-frame input, useful with current input for edge and drag calculations.
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] const FrameInput& getPreviousFrameInput() const noexcept;

	/** @brief Borrow this window's field manager directly for editing and caret operations. */
	[[nodiscard]] InputFieldManager& inputFields() noexcept { return inputFieldManager_; }

	/** @brief Inspect this window's fields and selections without modifying them. */
	[[nodiscard]] const InputFieldManager& inputFields() const noexcept {
		return inputFieldManager_;
	}

	/**
	 * @brief Borrow this window's shortcut manager directly.
	 * Register persistent bindings once, for example during setup through
	 * AppService::shortcuts(), or guard registration in a recurring build.
	 */
	[[nodiscard]] ShortcutManager& shortcuts() noexcept { return shortcutManager_; }

	/** @brief Inspect the shortcuts registered for this window. */
	[[nodiscard]] const ShortcutManager& shortcuts() const noexcept { return shortcutManager_; }

	/** @brief Borrow this window's popup manager directly for placement and dismissal. */
	[[nodiscard]] PopupManager& popups() noexcept { return popupManager_; }
	/** @brief Inspect this window's popup manager without modifying it. */
	[[nodiscard]] const PopupManager& popups() const noexcept { return popupManager_; }

	/**
	 * @brief Borrow the attached app-wide action manager directly. A detached UiManager throws FlowUiException.
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] ActionManager& actions();
	/**
	 * @brief Borrow the attached app-wide action manager directly. A detached UiManager throws FlowUiException.
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] const ActionManager& actions() const;
	/**
	 * @brief Invoke an action synchronously with this UI manager and window as the source.
	 *
	 * @return Invoked, Empty, Unbound or Disabled. Application effects persist.
	 * @throws FlowUiException when detached. Callback exceptions propagate unchanged.
	 *
	 * @code{.cpp}
	 * const FlowUi::ActionInvocationStatus outcome = ui.invoke(call);
	 * const bool invoked = outcome == FlowUi::ActionInvocationStatus::Invoked;
	 * @endcode
	 */
	[[nodiscard]] ActionInvocationStatus invoke(ActionCall call);
	/**
	 * @brief Copy text to the attached platform clipboard.
	 * @return Failure if detached, unsupported or the platform write fails.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = ui.setClipboardText("Copied text");
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] Status setClipboardText(std::string_view text) const noexcept;

	/**
	 * @brief Return an owned copy of clipboard text. An empty successful string is valid text; detached/platform failures are errors.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = ui.clipboardText();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const std::string pasted = std::move(*result);
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] Result<std::string> clipboardText() const noexcept;

	/**
	 * @brief Return whether the attached window currently supports immediate clipboard reads and writes; detached managers return false.
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] bool hasClipboardAccess() const noexcept;

	/**
	 * @brief Request a cursor shape for this frame.
	 * The highest priority wins. A later request can replace one of equal
	 * priority. Requests reset at the start of each frame.
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	void requestCursor(CursorType cursorType, uint8_t priority = 0) noexcept;

	/**
	 * @brief Resolve a family, weight and style using this window's prepared font view.
	 *
	 * @pre The manager is attached to its window. Faces loaded while building
	 * may first appear when a later frame prepares its view.
	 *
	 * @return A concrete face ID. Zero is the startup fallback and can also be
	 * an exact match. A missing family from FontManager::getFamilyId() instead
	 * uses the maximum FontFamilyId value.
	 *
	 * @code{.cpp}
	 * const FlowUi::FontId font = ui.resolveFont(family, 400, FlowUi::FontStyle::Normal);
	 * @endcode
	 */
	[[nodiscard]] FontId resolveFont(FontFamilyId familyId, uint32_t weight = 400,
									 FontStyle style = FontStyle::Normal) const noexcept;

	/**
	 * @brief Resolve an application-wide font family key using the prepared frame view.
	 *
	 * @pre The manager is attached. Faces added during this build may require
	 * a later frame's prepared view.
	 *
	 * @return A concrete face ID. Zero selects the startup fallback for invalid
	 * or unresolved keys and may also identify a matching face.
	 *
	 * @code{.cpp}
	 * const FlowUi::ResourceKey familyKey{"body"};
	 * const FlowUi::FontId font = ui.resolveFont(familyKey, 400, FlowUi::FontStyle::Normal);
	 * @endcode
	 */
	[[nodiscard]] FontId resolveFont(ResourceKey familyKey, uint32_t weight = 400,
									 FontStyle style = FontStyle::Normal) const noexcept;

	/**
	 * @brief Borrow the active theme, including any matching developer override.
	 *
	 * Check the result before calling result->get(). Reacquire the borrowed
	 * reference after registry changes or when leaving the override scope.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = ui.theme<FlowUi::FlowUiTheme>();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const FlowUi::FlowUiTheme& theme = result->get();
	 * const float fontSize = theme.fontSizeMedium;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	template <typename T>
	[[nodiscard]] Result<std::reference_wrapper<const T>> theme() const noexcept try {
#if FLOWUI_CONFIG_DEV_MODE
		for (auto* scope = dev_theme_scope_; scope; scope = scope->previous_)
			if (scope->payload_.type == detail::typeHash<T>() &&
				scope->payload_.payloadSize == sizeof(T))
				return std::cref(*static_cast<const T*>(scope->payload_.payload));
#endif
		return appThemes().template getActiveTheme<T>();
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerAccessTheme);
		return unexpectedError(error);
	}

	/**
	 * @brief Borrow the registered variant selected by ResourceKey, bypassing local overrides.
	 *
	 * Check the result before calling result->get(). Reacquire the borrowed
	 * reference after registry changes. For runtime keys keep the development
	 * spelling alive through lookup.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = ui.theme<FlowUi::FlowUiTheme>(FlowUi::ResourceKey{"light"});
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const FlowUi::FlowUiTheme& theme = result->get();
	 * const float fontSize = theme.fontSizeMedium;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	template <typename T>
	[[nodiscard]] Result<std::reference_wrapper<const T>>
	theme(ResourceKey variantName) const noexcept try {
		return appThemes().template getTheme<T>(variantName);
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::UiManagerAccessTheme);
		return unexpectedError(error);
	}

	/**
	 * @brief Borrow the active FlowUiTheme, including any matching developer override.
	 *
	 * Check the result before calling result->get(). Reacquire the borrowed
	 * reference after registry changes or when leaving the override scope.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = ui.flowTheme();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const FlowUi::FlowUiTheme& theme = result->get();
	 * const float fontSize = theme.fontSizeMedium;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] Result<std::reference_wrapper<const FlowUiTheme>> flowTheme() const noexcept;

	/**
	 * @brief Borrow the attached app-wide element manager directly. A detached UiManager throws FlowUiException.
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] ElementManager& elements();

	/**
	 * @brief Borrow the attached app-wide element manager directly. A detached UiManager throws FlowUiException.
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] const ElementManager& elements() const;

	/**
	 * @brief Return the window whose frame is built by this manager.
	 *
	 * @see @ref md_docs_2api_2ui__manager "UI Manager"
	 */
	[[nodiscard]] WindowId windowId() const noexcept { return window_; }

#if FLOWUI_CONFIG_DEV_MODE
	/** @brief Append development memory observations without taking ownership of the sink. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
	/** @brief Borrow the connected mutable development schema registry, or nullptr. */
	[[nodiscard]] devSystems::tooling::DevSchemaRegistry* devSchemaRegistry() noexcept {
		return devSchemaRegistry_;
	}
	/** @brief Borrow the connected immutable development schema registry, or nullptr. */
	[[nodiscard]] const devSystems::tooling::DevSchemaRegistry* devSchemaRegistry() const noexcept {
		return devSchemaRegistry_;
	}
	/** @brief Latest successfully completed Flow/Clay developer tree snapshot. */
	[[nodiscard]] const devSystems::tooling::DevTreeSnapshot& devTreeSnapshot() const noexcept;
	/** @brief Borrow this window's development tree capture service. */
	[[nodiscard]] devSystems::tooling::DevTreeCapture& devTreeCapture() noexcept;
	/** @brief Borrow this window's immutable development tree capture service. */
	[[nodiscard]] const devSystems::tooling::DevTreeCapture& devTreeCapture() const noexcept;
	/** @brief Supply the runtime evidence key before building a window frame. */
	void set_dev_evidence_context(uint64_t app_tick, uint64_t window_frame) noexcept {
		dev_evidence_tick_ = app_tick;
		dev_evidence_frame_ = window_frame;
	}
	/** @brief Gate optional inspection copies while keeping layout, state and overrides active. */
	void set_dev_tree_collection(bool enabled) noexcept { dev_tree_collection_ = enabled; }
	/** @brief Return whether optional development-tree inspection copies are enabled. */
	[[nodiscard]] bool dev_tree_collection() const noexcept { return dev_tree_collection_; }
	/** @brief Borrow the connected mutable development override engine, or nullptr. */
	[[nodiscard]] devSystems::tooling::DevOverrideEngine* devOverrideEngine() noexcept {
		return devOverrideEngine_;
	}
	/** @brief Borrow the connected immutable development override engine, or nullptr. */
	[[nodiscard]] const devSystems::tooling::DevOverrideEngine* devOverrideEngine() const noexcept {
		return devOverrideEngine_;
	}

	/**
	 * @brief Check whether UI construction is currently inside an active dev-internal element scope.
	 *
	 * When true, child elements (even standard library controls like FSEL::Button)
	 * are protected from developer override mutations and captured as internal dev elements.
	 */
	[[nodiscard]] bool isDevInternalScope() const noexcept {
		return devInternalScopeDepth_ > 0;
	}

	/** @brief Enter an internal dev element scope, shielding descendants from overrides. */
	void enterDevInternalScope() noexcept {
		++devInternalScopeDepth_;
	}

	/** @brief Leave an internal dev element scope. */
	void leaveDevInternalScope() noexcept {
		if (devInternalScopeDepth_ > 0) {
			--devInternalScopeDepth_;
		}
	}
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	/** @brief Observe the just-completed layout; valid only until this window begins its next frame. */
	[[nodiscard]] const InteractionSnapshot& dev_completed_interaction() const noexcept;
	/** @brief Layout-space window extent used by the most recent build, without switching Clay contexts. */
	[[nodiscard]] Clay_Dimensions dev_layout_dimensions() const noexcept;
	/** @brief Last completed UI identity, independent of optional development-tree collection. */
	[[nodiscard]] std::uint64_t dev_completed_window_frame() const noexcept;
	/** @brief Return the app tick owning the most recently completed window UI frame. */
	[[nodiscard]] std::uint64_t dev_completed_app_tick() const noexcept;
#endif

#if FLOWUI_CONFIG_DEV_MODE
	/**
	 * @brief Access developer tooling config.
	 *
	 * @return Mutable developer tooling configuration.
	 */
	[[nodiscard]] DevToolsConfig& devToolsConfig() noexcept;

	/**
	 * @brief Access developer tooling config.
	 *
	 * @return Immutable developer tooling configuration.
	 */
	[[nodiscard]] const DevToolsConfig& devToolsConfig() const noexcept;
#endif

#if FLOWUI_CONFIG_DEV_MODE
	/**
	 * @brief Temporarily override the active theme for nested builders.
	 * The borrowed payload must remain live until this scope restores its predecessor.
	 */
	class DevThemeScope {
	public:
		/** @brief Borrow payload for nested theme resolution until this scope is destroyed. */
		DevThemeScope(UiManager& ui, ThemeManager::DevThemePayloadView payload) noexcept
			: ui_(ui), payload_(payload), previous_(ui.dev_theme_scope_) {
			if (payload_.payload)
				ui_.dev_theme_scope_ = this;
		}
		/** @brief Restore the previous local theme resolver. */
		~DevThemeScope() { ui_.dev_theme_scope_ = previous_; }
		/** Copying would register two restorations for one theme override. */
		DevThemeScope(const DevThemeScope&) = delete;
		/** The saved theme chain cannot be reassigned. */
		DevThemeScope& operator=(const DevThemeScope&) = delete;

	private:
		friend class UiManager;
		UiManager& ui_;
		ThemeManager::DevThemePayloadView payload_{};
		DevThemeScope* previous_ = nullptr;
	};
	/** @brief Suppress callbacks in nested previews until this guard restores the prior depth. */
	class DevPassivePreviewScope {
	public:
		/** @brief Suppress typed interaction callbacks and protect nested preview nodes from overrides. */
		explicit DevPassivePreviewScope(UiManager& ui) noexcept : ui_(ui) {
			++ui_.dev_passive_preview_depth_;
			ui_.enterDevInternalScope();
		}
		/** @brief Restore the enclosing preview suppression and internal-scope depth. */
		~DevPassivePreviewScope() {
			ui_.leaveDevInternalScope();
			--ui_.dev_passive_preview_depth_;
		}
		/** Copying would decrement the preview depth twice. */
		DevPassivePreviewScope(const DevPassivePreviewScope&) = delete;
		/** An active preview scope cannot be reassigned. */
		DevPassivePreviewScope& operator=(const DevPassivePreviewScope&) = delete;

	private:
		UiManager& ui_;
	};
	/** @brief Whether all nested element callbacks must remain passive. */
	[[nodiscard]] bool isDevPassivePreview() const noexcept {
		return dev_passive_preview_depth_ != 0;
	}
#endif

#if FLOWUI_CONFIG_DEV_MODE
	/** @brief Internal window-owned timeline renderer; absent before runtime initialization. */
	[[nodiscard]] devSystems::interface_elements::DevMemoryHistoryController*
	memory_history_controller() const noexcept {
		return memory_history_controller_;
	}
	/** @brief Window-owned Performance timeline controller. */
	[[nodiscard]] devSystems::interface_elements::DevTimelineController*
	timeline_controller() const noexcept {
		return timeline_controller_;
	}
#endif
private:
	/** Prepare library identity/manager access before constructing arbitrary application parameters. */
	template <FlowElement Element, typename ResolveIdentity>
	[[nodiscard]] Result<ElementBuilder<Element>> createElementBuilder(
		ResolveIdentity&& resolveIdentity
#if FLOWUI_CONFIG_DEV_MODE
		, std::source_location sourceLocation, bool automaticIdentity = false
#endif
	) {
		auto elementManager = detail::catchResult<Result<std::reference_wrapper<ElementManager>>>(
			ErrorSite::UiManagerAccessElements, [&] { return std::ref(elements()); });
		if (!elementManager) {
			recordFrameError(elementManager.error());
			return unexpectedError(elementManager.error());
		}
		const FlowElementID parentId = currentFlowScope();
		auto resolvedId = detail::catchResult<Result<FlowElementID>>(ErrorSite::UiManagerDefineElement, [&] {
			return std::forward<ResolveIdentity>(resolveIdentity)(parentId);
		});
		if (!resolvedId) {
			recordFrameError(resolvedId.error());
			return unexpectedError(resolvedId.error());
		}
		try {
			return ElementBuilder<Element>(*this, elementManager->get(), windowId(), parentId, *resolvedId
#if FLOWUI_CONFIG_DEV_MODE
				, sourceLocation, automaticIdentity
#endif
			);
		} catch (...) {
			recordFrameError(detail::currentExceptionError(ErrorSite::UiManagerDefineElement));
			throw;
		}
	}

	mutable FlowUiError frameError_{};
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::interface_elements::DevTimelineController* timeline_controller_ = nullptr;
	devSystems::interface_elements::DevMemoryHistoryController* memory_history_controller_ =
		nullptr;
#endif
	friend class detail::AppRuntime;
	friend class ElementManager;
	friend class ActionManager;
	friend struct AppWindow;
	template <FlowElement Element>
	friend class ElementBuilder;
	template <typename Element>
	friend struct ElementBuildContext;
	template <typename Element>
	friend struct ElementInteractionContext;
#if FLOWUI_CONFIG_DEV_MODE
	// Internal builder bridge records frame-local identity diagnostics.
	friend void detail::claimFlowRootForDev(
		UiManager& uiManager,
		FlowElementID elementId,
		FlowDefinitionID definitionId,
		std::string_view fileName,
		uint32_t line,
		uint32_t column,
		std::string_view functionName,
		bool automaticIdentity);
	void claimClayBridgeForDev(
		detail::element::ElementInstanceKey instanceId,
		std::string_view debugName);
#endif

	UiManager() = default;
	void initStorage(detail::storage::StorageBinding& storage, WindowId window,
					 const AppConfig& config);
	void destroyStorage() noexcept;
	void setThemeManager(const ThemeManager* themeManager) noexcept { themeManager_ = themeManager; }
	void setElementManager(ElementManager* elementManager) noexcept { elementManager_ = elementManager; }
	void setActionManager(ActionManager* actionManager) noexcept { actionManager_ = actionManager; }
	void setImageManager(ImageManager* imageManager) noexcept { imageManager_ = imageManager; }
	void setIconManager(IconManager* iconManager) noexcept { iconManager_ = iconManager; }
	void setViewportManager(ViewPortManager* manager) noexcept { viewportManager_ = manager; }
	[[nodiscard]] Result<TextureRef*> typedViewportImageData(ViewportImageSource source,
		const std::type_info& payloadType, detail::renderer::ViewportPayloadSource payload,
		uint32_t occurrence, ViewportPresentation presentation) noexcept;
	[[nodiscard]] Status supplyViewportPayload(ViewportImageSource source, const std::type_info& payloadType,
											  detail::renderer::ViewportPayloadSource payload) noexcept;
#if FLOWUI_CONFIG_DEV_MODE
	void setDevTimingRecorder(devSystems::DevTimingRecorder* recorder) noexcept {
		devTimingRecorder_ = recorder;
	}
	void setDevSchemaRegistry(devSystems::tooling::DevSchemaRegistry* registry) noexcept {
		devSchemaRegistry_ = registry;
	}
	void setDevOverrideEngine(
		devSystems::tooling::DevOverrideEngine* engine) noexcept {
		devOverrideEngine_ = engine;
	}
	[[nodiscard]] devSystems::DevTimingRecorder* devTimingRecorder() const noexcept {
		return devTimingRecorder_;
	}
#endif
	const ThemeManager& appThemes() const;

	void beginFrame(const detail::storage::FrameToken& frame, const FrameInput& frameInput,
					const detail::manager_storage::FontFrameView& fontView, float screenWidth,
					float screenHeight, bool primaryPointerCanceled = false,
					const detail::input::InputState* input = nullptr, float inverseScale = 1.0f,
					bool suppressPrimary = false);
	void registerPointerPolicy(uint32_t clayId, uint64_t identity, PointerPolicy policy,
							   detail::manager_storage::PointerDeclaration kind =
								   detail::manager_storage::PointerDeclaration::Override,
							   bool skipEvents = false) noexcept;
	void suspendInteraction() noexcept;
	Clay_RenderCommandArray endFrame();
	/** Popup gating used by the window's viewport input observer. */
	[[nodiscard]] bool viewportPrimaryPointerSuppressed() const {
		return popupManager_.suppressesAllPrimaryPointerInput();
	}
	[[nodiscard]] uint32_t viewportSuppressedAnchor() const {
		return popupManager_.suppressedAnchorClayId();
	}
	const detail::InputFieldFrameOverrides& inputFieldFrameOverrides() const { return inputFieldManager_.frameOverrides(); }
	/** Bind the borrowed native clipboard/cursor bridge, including late storage creation. */
	void setPlatformServices(detail::platform::WindowPlatformServices* services) noexcept;
	void advanceFrameInteractionSnapshots();
	void cancelFrameState() noexcept;
	Clay_Dimensions measureText(Clay_StringSlice text, Clay_TextElementConfig* config) const;
	[[nodiscard]] FlowElementID currentFlowScope() const noexcept;
	[[nodiscard]] FlowElementID resolveLocalElementID(
		FlowElementID parent,
		FlowDefinitionID definition,
		LocalElementName name);
	[[nodiscard]] FlowElementID resolveLocalElementID(
		FlowElementID parent,
		FlowDefinitionID definition,
		RuntimeElementName name);
	[[nodiscard]] FlowElementID resolveIndexedElementID(
		FlowElementID parent,
		FlowDefinitionID definition,
		IndexedElementName name);
	[[nodiscard]] FlowElementID resolveAutomaticElementID(
		FlowElementID parent,
		FlowDefinitionID definition,
		AutoElementName name);
	[[nodiscard]] FlowElementID normalizeGlobalElementID(GlobalFlowID id);
	[[nodiscard]] FlowElementID normalizePartElementID(FlowElementPartID id) const noexcept;
	[[nodiscard]] FlowElementPartID resolveElementPartID(
		FlowDefinitionID ownerDefinition,
		FlowElementID owner,
		FlowElementPart part);
	[[nodiscard]] size_t pushFlowScope(FlowElementID id);
	void restoreFlowScope(size_t depth) noexcept;
	[[nodiscard]] size_t constructedElementDepth() const noexcept;
	void closeConstructedToDepth(
		size_t depth, bool warn, bool autoClosedAtFrameEnd = false) noexcept;
	void retainConstructedElement(
		Clay_ElementId clayId,
		FlowElementID flowId,
		size_t priorFlowScopeDepth
#if FLOWUI_CONFIG_DEV_MODE
		, devSystems::tooling::DevTreeCapture::Token treeToken
		, bool isDevInternal = false
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_TIMING_LEVEL >= 2
		, FlowDefinitionID definitionId = {}
#endif
		);
#if FLOWUI_CONFIG_DEV_MODE
	[[nodiscard]] std::string_view joinFlowDebugPath(
		std::string_view parent,
		std::string_view child);
	[[nodiscard]] std::string_view indexedFlowDebugName(IndexedElementName name);
	[[nodiscard]] std::string_view automaticFlowDebugName(AutoElementName name);
	[[nodiscard]] std::string_view globalFlowDebugName(GlobalFlowID id);
#endif

	char* allocBytes(size_t nBytes, size_t align = alignof(std::max_align_t));


private:
	
	InputFieldManager inputFieldManager_{};
	PopupManager popupManager_{};
	ShortcutManager shortcutManager_{};
	detail::platform::WindowPlatformServices* platformServices_ = nullptr;
	detail::storage::StorageBinding* storage_ = nullptr;
	const ThemeManager* themeManager_ = nullptr;
	ElementManager* elementManager_ = nullptr;
	ActionManager* actionManager_ = nullptr;
	ImageManager* imageManager_ = nullptr;
	IconManager* iconManager_ = nullptr;
	ViewPortManager* viewportManager_ = nullptr;
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::DevTimingRecorder* devTimingRecorder_ = nullptr;
	devSystems::tooling::DevSchemaRegistry* devSchemaRegistry_ = nullptr;
	devSystems::tooling::DevOverrideEngine* devOverrideEngine_ = nullptr;
	uint32_t devInternalScopeDepth_ = 0;
	uint32_t dev_passive_preview_depth_ = 0;
	DevThemeScope* dev_theme_scope_ = nullptr;
	uint64_t dev_evidence_tick_ = 0, dev_evidence_frame_ = 0;
	bool dev_tree_collection_ = true;
#endif
	WindowId window_ = InvalidWindowId;
	uint64_t stateHandle_ = 0;
	detail::manager_storage::UiManagerState* state_ = nullptr;

};

/** @} */

} //namespace FlowUi

#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"
