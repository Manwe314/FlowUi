#pragma once

#include "FlowUi/Public/Core/Service/resources/Resources.hpp"

#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "FlowUi/Public/Contracts/application/AppCallbacks.hpp"
#include "FlowUi/Public/Contracts/elementSystem/ElementConcepts.hpp"
#include "FlowUi/Public/Core/Service/RendererDiagnostics.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/AppConfig.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "FlowUi/Public/Core/Service/windows/WindowOperationTypes.hpp"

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
#if FLOWUI_CONFIG_ICON_MANAGER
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
 * Checked manager access returns WrongThread off the owner thread and
 * AppUnavailable while services are unavailable. In those contexts mainWindowId()
 * returns InvalidWindowId, hasWindow() and supportsMultipleWindows() return false,
 * and reportError() skips delivery. Query capabilities during setup or building.
 *
 * All requestWindow() overloads reserve an ID. Check hasWindow() before using
 * window-local managers. A provider without secondary windows returns
 * WindowOperationUnsupported. Requests during stop return AppUnavailable.
 * Retained callbacks and parameter copies can still borrow data. Keep that
 * data and any runtime name spelling alive through the last callback.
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
	/** @brief Checked borrow whose value does not extend the lifetime of the manager. */
	template <class Manager>
	using ManagerAccess = Result<std::reference_wrapper<Manager>>;

	/** @brief Borrow the application's asset root on the owner thread during setup or building.
	 * Returns ResourceNotFound when no root was configured or discovered. Copy the value to retain it.
	 * The renderer and default font use their own private search roots. */
	[[nodiscard]] ManagerAccess<const ResourceRoot> resources() const noexcept;

	/** The runtime lends a single service to its callbacks. */
	AppService(const AppService&) = delete;
	/** A service cannot be rebound to a different run. */
	AppService& operator=(const AppService&) = delete;
	/** The service address stays fixed while callbacks hold references. */
	AppService(AppService&&) = delete;
	/** Runtime ownership cannot be transferred by assignment. */
	AppService& operator=(AppService&&) = delete;

	/** @brief Borrow the shared font manager. */
	[[nodiscard]] ManagerAccess<FontManager> fonts() noexcept;
	/** @brief Borrow the shared font manager for observation. */
	[[nodiscard]] ManagerAccess<const FontManager> fonts() const noexcept;
	/** @brief Borrow the shared image manager. */
	[[nodiscard]] ManagerAccess<ImageManager> images() noexcept;
	/** @brief Borrow the shared image manager for observation. */
	[[nodiscard]] ManagerAccess<const ImageManager> images() const noexcept;
	/** @brief Borrow the shared theme manager. */
	[[nodiscard]] ManagerAccess<ThemeManager> themes() noexcept;
	/** @brief Borrow the shared theme manager for observation. */
	[[nodiscard]] ManagerAccess<const ThemeManager> themes() const noexcept;
	/** @brief Borrow the shared element manager. */
	[[nodiscard]] ManagerAccess<ElementManager> elements() noexcept;
	/** @brief Borrow the shared element manager for observation. */
	[[nodiscard]] ManagerAccess<const ElementManager> elements() const noexcept;
	/** @brief Borrow the shared action manager. */
	[[nodiscard]] ManagerAccess<ActionManager> actions() noexcept;
	/** @brief Borrow the shared action manager for observation. */
	[[nodiscard]] ManagerAccess<const ActionManager> actions() const noexcept;
#if FLOWUI_CONFIG_ICON_MANAGER
	/** @brief Borrow the shared icon manager when packaged. */
	[[nodiscard]] ManagerAccess<IconManager> icons() noexcept;
	/** @brief Borrow the shared icon manager for observation when packaged. */
	[[nodiscard]] ManagerAccess<const IconManager> icons() const noexcept;
#endif

	/** @brief Borrow the persistent shortcut manager for a live window. */
	[[nodiscard]] ManagerAccess<ShortcutManager> shortcuts(WindowId window) noexcept;
	/** @brief Borrow the persistent shortcut manager for observation. */
	[[nodiscard]] ManagerAccess<const ShortcutManager> shortcuts(WindowId window) const noexcept;
	/** @brief Borrow the persistent viewport manager for a live window. */
	[[nodiscard]] ManagerAccess<ViewPortManager> viewPorts(WindowId window) noexcept;
	/** @brief Borrow the persistent viewport manager for observation. */
	[[nodiscard]] ManagerAccess<const ViewPortManager> viewPorts(WindowId window) const noexcept;

	/** @brief Return InvalidWindowId after main retirement or outside the ready owner thread. */
	[[nodiscard]] WindowId mainWindowId() const noexcept;
	/** @brief True for a live, committed window on the ready owner thread. Pending IDs return false. */
	[[nodiscard]] bool hasWindow(WindowId window) const noexcept;
	/** @brief Check secondary window support. A false result off the ready owner thread is inconclusive. */
	[[nodiscard]] bool supportsMultipleWindows() const noexcept;
	/** @brief Observe the window operations supported for a live identity. */
	[[nodiscard]] Result<WindowOperationCapabilities>
	windowOperationCapabilities(WindowId window) const noexcept;

	/**
	 * @brief Request a secondary window with overrides of the effective main configuration.
	 *
	 * The runtime retains the builder and calls it with the window's UiManager.
	 * The single-element helpers below call draw() and require a drawable tag.
	 * For a construct-only root use this callback form. The example uses the
	 * construction hook of \c Counter in the @ref md_docs_2api_2elements "Element API".
	 * @code{.cpp}
	 * auto reserved = app.requestWindow(FlowUi::WindowConfigOverrides{},
	 *     [](FlowUi::AppService&, FlowUi::UiManager& ui) {
	 *         ui.createElement(counter, "root").construct();
	 *         ui.drawConstructed();
	 *     });
	 * if (!reserved)
	 *     return FlowUi::unexpectedError(reserved.error());
	 * @endcode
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

	/** @brief Retain the builder with a complete window configuration.
	 * @return A reserved ID pending acquisition, or a request error. Check hasWindow() for readiness. */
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

	/** @brief Reserve a window for a drawable element. Copy the tag and parameters.
	 * Pointers and views in the copy still borrow their targets through rendering.
	 * @return A reserved ID pending acquisition, or a request error. */
	template <FlowElement Element>
	[[nodiscard]] Result<WindowId> requestWindow(const WindowConfigOverrides& config,
												 const Element& element,
												 const ParametersOf<Element>& parameters,
												 LocalElementName localName = LocalElementName{"window/root-element"}) noexcept;
	/** @brief Reserve a window that draws the tag with a copy of its default parameters.
	 * @return A reserved ID pending acquisition, or a request error. */
	template <FlowElement Element>
		requires std::default_initializable<ParametersOf<Element>>
	[[nodiscard]] Result<WindowId> requestWindow(const WindowConfigOverrides& config,
												 const Element& element) noexcept;
	/** @brief Reserve a window and configure its drawable root before each draw().
	 * The retained configurator receives the builder and window ID. Returning void or
	 * a successful Status allows drawing. Failure or an exception aborts this build.
	 * @return A reserved ID pending acquisition, or a request error. */
	template <FlowElement Element, class Configurator>
		requires detail::AppCallback<Configurator, ElementBuilder<Element>&, WindowId>
	[[nodiscard]] Result<WindowId> requestWindow(
		const WindowConfigOverrides& config, const Element& element,
		Configurator&& configurator,
		LocalElementName localName = LocalElementName{"window/root-element"}) noexcept;
	/** @brief Reserve a window for a drawable root. Retain the shared parameter object
	 * and copy its current contents into the builder each frame. Nested views still borrow.
	 * @return A reserved ID pending acquisition. A null pointer fails with InvalidWindowConfiguration. */
	template <FlowElement Element>
	[[nodiscard]] Result<WindowId> requestWindow(
		const WindowConfigOverrides& config, const Element& element,
		std::shared_ptr<ParametersOf<Element>> sharedParameters,
		LocalElementName localName = LocalElementName{"window/root-element"}) noexcept;

	/** @brief Cancel a pending reservation or request retirement of a live window.
	 * Closing the main window also requests stop when AppConfig::stopOnMainWindowClose
	 * is enabled. Success can precede actual destruction. */
	[[nodiscard]] Status requestWindowClose(WindowId window) noexcept;
	/** @brief Request native minimization when supported. */
	[[nodiscard]] Status minimizeWindow(WindowId window) noexcept;
	/** @brief Toggle native maximization when supported. */
	[[nodiscard]] Status toggleWindowMaximized(WindowId window) noexcept;
	/** @brief Toggle native fullscreen when supported. */
	[[nodiscard]] Status toggleWindowFullscreen(WindowId window) noexcept;
	/** @brief Set the title of a live window, retaining the text if the change is deferred. */
	[[nodiscard]] Status setWindowTitle(WindowId window, std::string_view title) noexcept;
	/** @brief Request orderly stop. Check the returned Status before assuming acceptance.
	 * Retirement begins at a safe boundary on the owner thread. */
	[[nodiscard]] Status requestStop() noexcept;

	/** @brief Observe window dimensions in screen coordinates. */
	[[nodiscard]] Result<std::pair<int, int>> windowSize(WindowId window) const noexcept;
	/** @brief Observe window dimensions in framebuffer pixels. */
	[[nodiscard]] Result<std::pair<int, int>> framebufferSize(WindowId window) const noexcept;
	/** @brief Observe the live window's input configuration. */
	[[nodiscard]] Result<WindowInputConfig> windowInputConfig(WindowId window) const noexcept;
	/** @brief Apply input settings to a live window.
	 * During an active frame success means the runtime queued a copy. Reading
	 * windowInputConfig() may still give the previous settings until application. */
	[[nodiscard]] Status setWindowInputConfig(WindowId window, const WindowInputConfig& config) noexcept;
	/** @brief Observe whether raw mouse motion is available for this window. */
	[[nodiscard]] Result<bool> supportsRawMouseMotion(WindowId window) const noexcept;
	/** @brief Read synchronous clipboard text through a supported window provider. */
	[[nodiscard]] Result<std::string> clipboardText(WindowId window) const noexcept;
	/** @brief Write synchronous clipboard text through a supported window provider. */
	[[nodiscard]] Status setClipboardText(WindowId window, std::string_view text) noexcept;

	/** @brief Read a runtime snapshot of delivered execution outcomes.
	 * Use rendererBuildInformation() for capabilities compiled into the package. */
	[[nodiscard]] Result<RendererDiagnosticsSnapshot> rendererDiagnostics() const noexcept;
	/** @brief Forward an error to configured observers on the ready owner thread.
	 * Calls from other threads or while services are unavailable are silently ignored. */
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
