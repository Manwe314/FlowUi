#pragma once
#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Contracts/platform/EventBindingConcept.hpp"
#include "FlowUi/Private/Contracts/platform/PlatformInputConcept.hpp"
#include "FlowUi/Private/Contracts/platform/PlatformRuntimeConcept.hpp"
#include "FlowUi/Private/Contracts/platform/PlatformWindowConcept.hpp"
#include <concepts>
#include <cstdint>
#include <string>
#include <string_view>
#include <type_traits>

namespace FlowUi::detail::platform {
/** Complete graphics-neutral host coordinator with a typed live presentation target.
 * Callback-driven services return without waiting for a future owner turn. Retry initialization
 * and binding with the retained inputs, even before ordinary event polling starts. Quiescence
 * revokes sink access before returning, including after partial binding. Shutdown must accept
 * partial state and prevent late results from reaching released windows or a later launch.
 */
template <class Service>
concept PlatformProviderServiceConcept =
	PlatformRuntimeConcept<typename Service::PlatformRuntime> &&
	PlatformWindowConcept<typename Service::PlatformWindow, typename Service::PlatformRuntime> &&
	PlatformWindowInputConcept<typename Service::PlatformWindowInput,
							   typename Service::PlatformWindow> &&
	EventBindingConcept<typename Service::EventBinding, typename Service::PlatformWindow,
						typename Service::PlatformWindowInput> &&
	std::is_nothrow_default_constructible_v<Service> && std::is_nothrow_destructible_v<Service> &&
	std::is_nothrow_default_constructible_v<typename Service::WindowState> &&
	std::is_nothrow_destructible_v<typename Service::WindowState> &&
	requires(Service& service, const Service& observed, typename Service::WindowState& state,
			 const typename Service::WindowState& observedState,
			 const PlatformConfig& platformConfig, const WindowConfig& windowConfig,
			 const WindowInputConfig& inputConfig, WindowId target, InputSink& sink,
			 const typename Service::PresentationTarget& presentationTarget, std::string_view text,
			 CursorType cursor, bool flag) {
		requires std::same_as<decltype(Service::contractRevision), const std::uint32_t>;
		requires Service::contractRevision == platformContractRevision;
		requires std::same_as<decltype(Service::mayDeferInitialization), const bool>;
		typename std::bool_constant<Service::mayDeferInitialization>;
		requires std::same_as<decltype(Service::mayDeferWindowBinding), const bool>;
		typename std::bool_constant<Service::mayDeferWindowBinding>;
		requires std::same_as<decltype(Service::supportsMultipleWindows), const bool>;
		typename std::bool_constant<Service::supportsMultipleWindows>;
		requires std::same_as<decltype(&Service::validateOwnerThread), Status (*)() noexcept>;
		requires std::same_as<decltype(&Service::validateOptions),
							  Status (*)(const PlatformOptions&) noexcept>;
		{
			service.initialize(platformConfig)
		} -> std::same_as<StepResult<Service::mayDeferInitialization>>;
		{ service.pollEvents() } -> std::same_as<Status>;
		{ service.shutdown() } noexcept -> std::same_as<void>;
		{ observed.ready() } noexcept -> std::same_as<bool>;
		{ observed.windowReady(observedState) } noexcept -> std::same_as<bool>;
		{ observed.validateWindowOwner(observedState) } noexcept -> std::same_as<Status>;
		{
			service.initializeWindow(state, target, windowConfig, sink)
		} -> std::same_as<StepResult<Service::mayDeferWindowBinding>>;
		{ service.refreshInput(state) } -> std::same_as<Status>;
		{ service.quiesceWindow(state) } noexcept -> std::same_as<void>;
		{ service.shutdownWindow(state) } noexcept -> std::same_as<void>;
		{
			observed.presentationTarget(observedState)
		} noexcept -> std::same_as<typename Service::PresentationTarget>;
		{ observed.hostTargetSnapshot(observedState) } noexcept -> std::same_as<HostTargetSnapshot>;
		{
			observed.validatePresentationTarget(presentationTarget)
		} noexcept -> std::same_as<Status>;
		{ observed.shouldClose(observedState) } noexcept -> std::same_as<bool>;
		{ service.setShouldClose(state, flag) } noexcept -> std::same_as<void>;
		{
			observed.windowOperationCapabilities(observedState)
		} noexcept -> std::same_as<WindowOperationCapabilities>;
		{ service.requestWindowClose(state) } noexcept -> std::same_as<Status>;
		{ service.minimizeWindow(state) } noexcept -> std::same_as<Status>;
		{ service.toggleWindowMaximized(state) } noexcept -> std::same_as<Status>;
		{ service.toggleWindowFullscreen(state) } noexcept -> std::same_as<Status>;
		{ observed.windowExtent(observedState) } noexcept -> std::same_as<LogicalExtent2D>;
		{ observed.framebufferExtent(observedState) } noexcept -> std::same_as<PixelExtent>;
		{ service.setTitle(state, text) } -> std::same_as<Status>;
		{ service.setInputConfig(state, inputConfig) } -> std::same_as<Status>;
		{ observed.inputConfig(observedState) } noexcept -> std::same_as<WindowInputConfig>;
		{ observed.supportsRawMouseMotion(observedState) } noexcept -> std::same_as<bool>;
		{ service.setClipboardText(state, text) } -> std::same_as<Status>;
		{ observed.clipboardText(observedState) } -> std::same_as<Result<std::string>>;
		{ observed.hasClipboardAccess(observedState) } noexcept -> std::same_as<bool>;
		{ service.setCursor(state, cursor) } -> std::same_as<Status>;
		{ service.setVisible(state, flag) } noexcept -> std::same_as<Status>;
		{ service.requestFocus(state) } noexcept -> std::same_as<Status>;
		{ observed.isFocused(observedState) } noexcept -> std::same_as<bool>;
		{ observed.isVisible(observedState) } noexcept -> std::same_as<bool>;
		{ observed.isMinimized(observedState) } noexcept -> std::same_as<bool>;
	};
} // namespace FlowUi::detail::platform
