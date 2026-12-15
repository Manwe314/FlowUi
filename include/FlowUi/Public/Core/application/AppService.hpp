#pragma once

#include "FlowUi/Public/Core/resources/Resources.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "FlowUi/Public/Contracts/application/AppCallbacks.hpp"
#include "FlowUi/Public/Contracts/elementSystem/ElementConcepts.hpp"
#include "FlowUi/Public/Core/application/RendererDiagnostics.hpp"
#include "FlowUi/Public/Core/configuration/AppConfig.hpp"
#include "FlowUi/Public/Core/identificationTypes/ElementID.hpp"
#include "FlowUi/Public/Core/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/managers/types/WindowOperationTypes.hpp"

namespace FlowUi {

namespace detail {
class AppRuntime;
struct NativeAppAccess;
struct DevAppAccess;
struct RuntimeTestAccess;
}

struct FontManager;
class ImageManager;
class ThemeManager;
class ElementManager;
class ActionManager;
class ShortcutManager;
class ViewPortManager;
#if FLOWUI_INCLUDE_ICON_MANAGER
class IconManager;
#endif
template <FlowElement Element>
class ElementBuilder;

/** @addtogroup flowui_app
 * @{
 */

/**
 * @brief Checked access to the managers and managed windows of a running application.
 *
 * The service is borrowed by ready setup and builders on the application's owner
 * thread. Shared managers remain owned by the runtime. Window-local manager
 * references expire when their window retires. Use the UiManager passed to the
 * builder for transient UI work.
 *
 * @par Example
 * @code{.cpp}
 * auto fonts = application.fonts();
 * if (!fonts)
 *     return FlowUi::unexpectedError(fonts.error());
 * auto& fontManager = fonts->get();
 * @endcode
 */
class AppService final {
public:
	/** Checked borrow whose value does not extend the lifetime of the manager. */
	template <class Manager>
	using ManagerAccess = Result<std::reference_wrapper<Manager>>;

	/** Borrow the application's asset root on the owner thread during setup or building.
	 * Returns ResourceNotFound when no root was declared. Copy the value to retain it.
	 * The renderer and default font use their own private search roots. */
	[[nodiscard]] ManagerAccess<const ResourceRoot> resources() const noexcept;

	AppService(const AppService&) = delete;
	AppService& operator=(const AppService&) = delete;
	AppService(AppService&&) = delete;
	AppService& operator=(AppService&&) = delete;

	/** Borrow the shared font manager. */
	[[nodiscard]] ManagerAccess<FontManager> fonts() noexcept;
	/** Borrow the shared font manager for observation. */
	[[nodiscard]] ManagerAccess<const FontManager> fonts() const noexcept;
	/** Borrow the shared image manager. */
	[[nodiscard]] ManagerAccess<ImageManager> images() noexcept;
	/** Borrow the shared image manager for observation. */
	[[nodiscard]] ManagerAccess<const ImageManager> images() const noexcept;
	/** Borrow the shared theme manager. */
	[[nodiscard]] ManagerAccess<ThemeManager> themes() noexcept;
	/** Borrow the shared theme manager for observation. */
	[[nodiscard]] ManagerAccess<const ThemeManager> themes() const noexcept;
	/** Borrow the shared element manager. */
	[[nodiscard]] ManagerAccess<ElementManager> elements() noexcept;
	/** Borrow the shared element manager for observation. */
	[[nodiscard]] ManagerAccess<const ElementManager> elements() const noexcept;
	/** Borrow the shared action manager. */
	[[nodiscard]] ManagerAccess<ActionManager> actions() noexcept;
	/** Borrow the shared action manager for observation. */
	[[nodiscard]] ManagerAccess<const ActionManager> actions() const noexcept;
#if FLOWUI_INCLUDE_ICON_MANAGER
	/** Borrow the shared icon manager when packaged. */
	[[nodiscard]] ManagerAccess<IconManager> icons() noexcept;
	/** Borrow the shared icon manager for observation when packaged. */
	[[nodiscard]] ManagerAccess<const IconManager> icons() const noexcept;
#endif

	/** Borrow the persistent shortcut manager for a live window. */
	[[nodiscard]] ManagerAccess<ShortcutManager> shortcuts(WindowId window) noexcept;
	/** Borrow the persistent shortcut manager for observation. */
	[[nodiscard]] ManagerAccess<const ShortcutManager> shortcuts(WindowId window) const noexcept;
	/** Borrow the persistent viewport manager for a live window. */
	[[nodiscard]] ManagerAccess<ViewPortManager> viewPorts(WindowId window) noexcept;
	/** Borrow the persistent viewport manager for observation. */
	[[nodiscard]] ManagerAccess<const ViewPortManager> viewPorts(WindowId window) const noexcept;

	/** Return the live main window's identity, or InvalidWindowId after retirement. */
	[[nodiscard]] WindowId mainWindowId() const noexcept;
	/** Observe whether an identity has committed and still admits work. */
	[[nodiscard]] bool hasWindow(WindowId window) const noexcept;
	/** Observe whether the selected native package supports managed secondary windows. */
	[[nodiscard]] bool supportsMultipleWindows() const noexcept;
	/** Observe the window operations supported for a live identity. */
	[[nodiscard]] Result<WindowOperationCapabilities>
	windowOperationCapabilities(WindowId window) const noexcept;

	/**
	 * @brief Request a secondary window with overrides of the effective main configuration.
	 *
	 * @return Reserved identity or an acceptance error. hasWindow() becomes true
	 * only after acquisition commits at a runtime safe point.
	 */
	template <class Build>
		requires detail::AppCallback<Build, AppService&, UiManager&>
	[[nodiscard]] Result<WindowId>
	requestWindow(const WindowConfigOverrides& config, Build&& build) noexcept {
		auto retained = detail::retainAppCallback<detail::WindowBuild>(
			std::forward<Build>(build), ErrorSite::AppCreateWindow);
		if (!retained)
			return unexpectedError(retained.error());
		return enqueueWindow(config, std::move(*retained));
	}

	/** Request a secondary window with a complete owned native configuration. */
	template <class Build>
		requires detail::AppCallback<Build, AppService&, UiManager&>
	[[nodiscard]] Result<WindowId>
	requestWindow(const WindowConfig& config, Build&& build) noexcept {
		auto retained = detail::retainAppCallback<detail::WindowBuild>(
			std::forward<Build>(build), ErrorSite::AppCreateWindow);
		if (!retained)
			return unexpectedError(retained.error());
		return enqueueWindow(config, std::move(*retained));
	}

	/** Request a managed element window retaining copies of its parameters. */
	template <FlowElement Element>
	[[nodiscard]] Result<WindowId> requestWindow(const WindowConfigOverrides& config,
												 const Element& element,
												 const ParametersOf<Element>& parameters,
												 LocalElementName localName = LocalElementName{"window/root-element"}) noexcept;
	/** Request a managed element window with default-constructed parameters. */
	template <FlowElement Element>
		requires std::default_initializable<ParametersOf<Element>>
	[[nodiscard]] Result<WindowId> requestWindow(const WindowConfigOverrides& config,
												 const Element& element) noexcept;
	/** Request a managed element window with a per-frame configurator. */
	template <FlowElement Element, class Configurator>
		requires detail::AppCallback<Configurator, ElementBuilder<Element>&, WindowId>
	[[nodiscard]] Result<WindowId> requestWindow(
		const WindowConfigOverrides& config, const Element& element,
		Configurator&& configurator,
		LocalElementName localName = LocalElementName{"window/root-element"}) noexcept;
	/** Request a managed element window retaining the shared parameters. */
	template <FlowElement Element>
	[[nodiscard]] Result<WindowId> requestWindow(
		const WindowConfigOverrides& config, const Element& element,
		std::shared_ptr<ParametersOf<Element>> sharedParameters,
		LocalElementName localName = LocalElementName{"window/root-element"}) noexcept;

	/** Cancel a reserved window or request retirement of a live window. */
	[[nodiscard]] Status requestWindowClose(WindowId window) noexcept;
	/** Request native minimization when supported. */
	[[nodiscard]] Status minimizeWindow(WindowId window) noexcept;
	/** Toggle native maximization when supported. */
	[[nodiscard]] Status toggleWindowMaximized(WindowId window) noexcept;
	/** Toggle native fullscreen when supported. */
	[[nodiscard]] Status toggleWindowFullscreen(WindowId window) noexcept;
	/** Set the title of a live window, retaining the text if the change is deferred. */
	[[nodiscard]] Status setWindowTitle(WindowId window, std::string_view title) noexcept;
	/** Latch orderly stop. Retirement begins at a safe boundary on the owner thread. */
	[[nodiscard]] Status requestStop() noexcept;

	/** Observe window dimensions in screen coordinates. */
	[[nodiscard]] Result<std::pair<int, int>> windowSize(WindowId window) const noexcept;
	/** Observe window dimensions in framebuffer pixels. */
	[[nodiscard]] Result<std::pair<int, int>> framebufferSize(WindowId window) const noexcept;
	/** Observe the live window's input configuration. */
	[[nodiscard]] Result<WindowInputConfig> windowInputConfig(WindowId window) const noexcept;
	/** Apply input configuration to the live window. */
	[[nodiscard]] Status setWindowInputConfig(WindowId window, const WindowInputConfig& config) noexcept;
	/** Observe whether raw mouse motion is available for this window. */
	[[nodiscard]] Result<bool> supportsRawMouseMotion(WindowId window) const noexcept;
	/** Read synchronous clipboard text through a supported window provider. */
	[[nodiscard]] Result<std::string> clipboardText(WindowId window) const noexcept;
	/** Write synchronous clipboard text through a supported window provider. */
	[[nodiscard]] Status setClipboardText(WindowId window, std::string_view text) noexcept;

	/** Observe delivered execution outcomes without exposing native graphics objects. */
	[[nodiscard]] Result<RendererDiagnosticsSnapshot> rendererDiagnostics() const noexcept;
	/** Report an application error through the runtime's configured destinations. */
	void reportError(FlowUiError error) const noexcept;

private:
	friend class detail::AppRuntime;
	friend struct detail::NativeAppAccess;
	friend struct detail::DevAppAccess;
	friend struct detail::RuntimeTestAccess;

	explicit AppService(detail::AppRuntime& runtime) noexcept : runtime_(runtime) {}
	~AppService() noexcept = default;

	[[nodiscard]] Result<WindowId> enqueueWindow(
		const WindowConfigOverrides& config, detail::WindowBuild build) noexcept;
	[[nodiscard]] Result<WindowId> enqueueWindow(
		const WindowConfig& config, detail::WindowBuild build) noexcept;

	detail::AppRuntime& runtime_;
};

/** @} */
} // namespace FlowUi
