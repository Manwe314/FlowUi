#pragma once

#include <string_view>

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include "FlowUi/Public/Core/Service/AppService.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementBuilder.hpp"

namespace FlowUi::devSystems::interface_elements {

struct DevInterfaceHeaderParameters {
	AppService* app = nullptr;
	DevInterfaceState* interfaceState = nullptr;
	WindowId interfaceWindowId = InvalidWindowId;
};

struct DevInterfaceHeaderResources {
	TextureRef undoIcon{};
	TextureRef redoIcon{};
	TextureRef history_icon{};
	TextureRef settings_icon{};

	DevInterfaceHeaderResources() = default;
	explicit DevInterfaceHeaderResources(AppService& app);
};

/* Closed, build-only owner of the permanent developer-interface header. */
struct DevInterfaceHeader {
	using Parameters = DevInterfaceHeaderParameters;
	using Resources = DevInterfaceHeaderResources;
	using BuildContext = ElementBuildContext<DevInterfaceHeader>;

	static constexpr FlowDefinitionID definitionId =
		DefinitionID("flowui.dev_interface.header");
	static constexpr std::string_view debugName = "Developer Interface Header";
	static constexpr bool isDevInternal = true;

	static void buildElement(BuildContext& context);
};

inline constexpr DevInterfaceHeader kDevInterfaceHeader{};
static_assert(DrawableFlowElement<DevInterfaceHeader>);

} // namespace FlowUi::devSystems::interface_elements

#endif
