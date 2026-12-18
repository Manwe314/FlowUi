/** @file
 * @brief Template definitions for AppService's managed single-element windows; public contracts are declared in AppService.hpp.
 */
#pragma once

#include <functional>
#include <memory>
#include <utility>

#include "FlowUi/Private/Core/UserInterface/elementSystem/ElementWindowRoot.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"

namespace FlowUi {

/**
 * @brief Define a checked managed element window retaining copied parameters.
 * @return A reserved window identity or the original creation/retention error.
 * @note Requests are accepted on the owner thread. Deferred ordinary
 * builder/configurator exceptions are contained by managed frame dispatch;
 * captured references must remain valid until their last callback finishes.
 * @see AppService::requestWindow
 */
template <FlowElement Element>
Result<WindowId> AppService::requestWindow(const WindowConfigOverrides& overrides, const Element& element,
								   const ParametersOf<Element>& params, LocalElementName localName) noexcept try {
	return requestWindow(overrides, [element, params,
									localName](AppService&, UiManager& ui) mutable {
		detail::drawWindowRoot(
			ui, [&] {
			auto builder = ui.createElement(element, localName);
			(void)builder.setParameters(params);
			builder.draw();
		});
	});
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppCreateWindow));
}

/**
 * @brief Define a checked managed element window with default-constructed parameters.
 * @return A reserved window identity or the original creation/retention error.
 * @note Requests are accepted on the owner thread. Deferred ordinary
 * builder/configurator exceptions are contained by managed frame dispatch;
 * captured references must remain valid until their last callback finishes.
 * @see AppService::requestWindow
 */
template <FlowElement Element>
	requires std::default_initializable<ParametersOf<Element>>
Result<WindowId> AppService::requestWindow(const WindowConfigOverrides& overrides,
	const Element& element) noexcept try {
	const ParametersOf<Element> parameters{};
	return requestWindow(overrides, element, parameters);
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppCreateWindow));
}

/**
 * @brief Define a checked managed element window with an owned per-frame configurator.
 * @return A reserved window identity or the original creation/retention error.
 * @note Requests are accepted on the owner thread. Deferred ordinary
 * builder/configurator exceptions are contained by managed frame dispatch;
 * captured references must remain valid until their last callback finishes.
 * @see AppService::requestWindow
 */
template <FlowElement Element, class Configurator>
	requires detail::AppCallback<Configurator, ElementBuilder<Element>&, WindowId>
Result<WindowId>
AppService::requestWindow(const WindowConfigOverrides& overrides, const Element& element,
						  Configurator&& configurator, LocalElementName localName) noexcept try {
	using Configure = ::FlowUi::detail::OwnedCallback<Status(ElementBuilder<Element>&, WindowId)>;
	auto retained = detail::retainAppCallback<Configure>(
		std::forward<Configurator>(configurator), ErrorSite::AppCreateWindow);
	if (!retained)
		return unexpectedError(retained.error());
	return requestWindow(overrides, [element, configure = std::move(*retained),
									 localName](AppService&, UiManager& ui) mutable {
		detail::drawWindowRoot(ui, [&] {
			auto builder = ui.createElement(element, localName);
			detail::requireApiSuccess(configure(builder, ui.windowId()));
			builder.draw();
		});
	});
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppCreateWindow));
}

/**
 * @brief Define a checked managed element window retaining shared parameter ownership.
 * @return A reserved window identity or the original creation/retention error.
 * @note Requests are accepted on the owner thread. Deferred ordinary
 * builder/configurator exceptions are contained by managed frame dispatch;
 * captured references must remain valid until their last callback finishes.
 * @see AppService::requestWindow
 */
template <FlowElement Element>
Result<WindowId> AppService::requestWindow(const WindowConfigOverrides& overrides,
											const Element& element,
											std::shared_ptr<ParametersOf<Element>> sharedParams,
											LocalElementName localName) noexcept try {
	if (!sharedParams) {
		return unexpectedError(
			makeError(ErrorCode::InvalidWindowConfiguration, ErrorSite::AppCreateWindow));
	}
	return requestWindow(overrides, [element, sharedParams = std::move(sharedParams),
									localName](AppService&, UiManager& ui) {
		detail::drawWindowRoot(
			ui, [&] {
			auto builder = ui.createElement(element, localName);
			(void)builder.setParameters(*sharedParams);
			builder.draw();
		});
	});
} catch (...) {
	return unexpectedError(detail::currentExceptionError(ErrorSite::AppCreateWindow));
}

} // namespace FlowUi
