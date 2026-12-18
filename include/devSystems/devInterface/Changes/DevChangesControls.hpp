#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devInterface/Changes/DevChangesContentParameters.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"
namespace FlowUi::devSystems::interface_elements {
/* Open whole-plan Output review and commit the reviewed manifest with the sole Bake action. */
struct DevChangesControls {
	using Parameters = DevChangesContentParameters;
	using BuildContext = ElementBuildContext<DevChangesControls>;
	static constexpr FlowDefinitionID definitionId =
		DefinitionID("flowui.dev_interface.changes.controls");
	static constexpr std::string_view debugName = "Changes Review Controls";
	static constexpr bool isDevInternal = true;
	static void buildElement(BuildContext& context);
};
inline constexpr DevChangesControls kDevChangesControls{};
} // namespace FlowUi::devSystems::interface_elements
#endif
