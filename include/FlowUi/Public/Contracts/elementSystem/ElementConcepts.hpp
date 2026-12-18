#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#include "FlowUi/Private/Contracts/elementSystem/ElementTraits.hpp"
#include "FlowUi/Public/Contracts/elementSystem/ElementStatePolicy.hpp"
#include "FlowUi/Public/Contracts/elementSystem/ElementTypes.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ElementID.hpp"
#include "clay.h"

namespace FlowUi {

/** @brief Parameter payload declared by Element, or NoElementParameters when omitted. */
template <typename Element>
using ParametersOf = typename decltype(
	detail::element::parametersTypeIdentity<Element>())::type;


/** @brief Whether Element declares a nested State type for per-window instance storage. */
template <typename Element>
concept HasState = detail::element::hasStateCapability<Element>();

/** @brief Whether Element declares a nested Resources type for immutable app-wide storage. */
template <typename Element>
concept HasResources = detail::element::hasResourcesCapability<Element>();

/** @brief Element definition that declares semantic part metadata through nested Parts. */
template <typename Element>
concept HasParts = detail::element::hasPartsCapability<Element>();

/** @brief State payload declared by Element; available only for HasState definitions. */
template <typename Element>
	requires HasState<Element>
using StateOf = typename decltype(
	detail::element::stateTypeIdentity<Element>())::type;

/** @brief Resource payload declared by Element; available only for HasResources definitions. */
template <typename Element>
	requires HasResources<Element>
using ResourcesOf = typename decltype(
	detail::element::resourcesTypeIdentity<Element>())::type;

/**
 * @brief An empty element definition tag with a build or construct hook.
 *
 * The complete tag must be trivially default constructible and trivially
 * copyable, with a nonzero constexpr FlowDefinitionID. Optional Parameters must
 * be default constructible. State requires default construction and noexcept
 * destruction. Resources must support construction from AppService& or default
 * construction and be nothrow destructible. Parts must be a complete class type.
 *
 * Named hooks accept their corresponding context and return void, except
 * constructElement(), which returns Clay_ElementDeclaration. Optional statePolicy,
 * debugName and isDevInternal metadata must be constexpr. A static pointerPolicy
 * can replace the hook-based defaults described by ElementBuilder::setPointerPolicy().
 */
template <typename Element>
concept FlowElement = detail::element::FinalFlowElementContract<Element>;

/**
 * @brief Check a complete element definition with descriptive compile-time assertions.
 * Use static_assert after the definition. A valid element returns true.
 *
 * @see @ref md_docs_2api_2elements "Element API"
 */
template <typename Element>
[[nodiscard]] consteval bool validate_flow_element() noexcept {
	return detail::element::validate_flow_element_contract<
		Element, detail::element::element_diagnostic_name<Element>()>();
}

/** @brief Flow element that supports ElementBuilder::draw(). */
template <typename Element>
concept DrawableFlowElement =
	FlowElement<Element> && detail::element::HasBuildElementHook<Element>;

/** @brief Flow element that supports ElementBuilder::construct(). */
template <typename Element>
concept ConstructibleFlowElement =
	FlowElement<Element> && detail::element::HasConstructElementHook<Element>;

} // namespace FlowUi
