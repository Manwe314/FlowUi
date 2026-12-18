#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementSet.hpp"
namespace FlowUi::devSystems::tooling {
/** @brief Declare a named typed set without preparing resources or executing element builders.
 * Admission is an author contract: effective defaults must build without app side effects
 * or floating/pop-up roots. Unknown types discovered at runtime remain unadmitted. */
template <FlowElement... Elements>
void register_element_catalogue(DevSchemaRegistry& registry, std::string_view name,
								ElementSet<Elements...>, bool admit_defaults = false) {
	(registry.template ensureElement<Elements>(), ...);
	(registry.template registerElementPreview<Elements>(name, admit_defaults), ...);
}
/** @brief Support the schema catalogue's existing pack representation through the same path. */
template <FlowElement... Elements>
void register_element_catalogue(DevSchemaRegistry& registry, std::string_view name,
								DevElementCatalogue<Elements...>, bool admit_defaults = false) {
	register_element_catalogue(registry, name, ElementSet<Elements...>{}, admit_defaults);
}
} // namespace FlowUi::devSystems::tooling
#endif
