#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FSEL/internal/SelectableSurfaceBehavior.hpp"
#include "devSystems/devInterface/Performance/Workbench/DevTimelineData.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceIcons.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevTheme.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include <array>
#include <cstdio>

namespace FlowUi::devSystems::interface_elements {
/* Shared state reference for the pinned header and two timeline card types. */
struct DevTimelineParameters {
	DevTimelineState* timeline = nullptr;
	DevPerformanceSelection* selection = nullptr;
	size_t card_index = 0;
	Clay_ElementId canvas_clip{};
	Clay_ElementId column_clip{};
};
/* Transport, depth and breadcrumb controls queue commands for the next Workbench build. */
struct DevTimelineButtonParameters {
	TimelineCommand command{};
	std::string label{};
	DevTimelineState* timeline = nullptr;
	ResourceKey icon_key{};
};
/* Cached conventional action icons shared by timeline and inspector controls. */
struct DevTimelineButtonResources {
	static constexpr auto keys = std::to_array<ResourceKey>(
		{interface_icons::kPreviousKey, interface_icons::kNextKey, interface_icons::kFitKey,
		 interface_icons::kExpandKey, interface_icons::kCollapseKey, interface_icons::kSettingsKey,
		 interface_icons::kShowKey, interface_icons::kHideKey, interface_icons::kPinKey,
		 interface_icons::kUnpinKey, interface_icons::kMoveUpKey, interface_icons::kMoveDownKey,
		 interface_icons::kCopyKey, interface_icons::kInspectKey});
	std::array<TextureRef, keys.size()> textures{};
	explicit DevTimelineButtonResources(AppService& app);
	/* Resolve a registered action without exposing the backing icon manager. */
	[[nodiscard]] TextureRef texture(ResourceKey key) const noexcept {
		for (size_t key_index = 0; key_index < keys.size(); ++key_index)
			if (keys[key_index] == key)
				return textures[key_index];
		return {};
	}
};
struct DevTimelineButton {
	using Parameters = DevTimelineButtonParameters;
	using State = FSEL::detail::selectable_surface::State;
	using Resources = DevTimelineButtonResources;
	using BuildContext = ElementBuildContext<DevTimelineButton>;
	using InteractionContext = ElementInteractionContext<DevTimelineButton>;
	static constexpr FlowDefinitionID definitionId =
		DefinitionID("flowui.dev_interface.performance.timeline.button");
	static constexpr std::string_view debugName = "Timeline Control";
	static constexpr bool isDevInternal = true;
	static void onPressed(InteractionContext& context);
	static void onReleased(InteractionContext& context);
	static void onHovered(InteractionContext& context);
	static void runLogic(InteractionContext& context);
	static void buildElement(BuildContext& context);
};
inline constexpr DevTimelineButton kDevTimelineButton{};

namespace timeline_ui {
[[nodiscard]] inline std::string milliseconds(uint64_t duration) {
	char text[48];
	std::snprintf(text, sizeof(text), "%.3f ms", double(duration) / 1e6);
	return text;
}
[[nodiscard]] inline Clay_ElementDeclaration row(float height) noexcept {
	Clay_ElementDeclaration declaration{};
	declaration.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_FIXED(height)};
	declaration.layout.childAlignment.y = CLAY_ALIGN_Y_CENTER;
	declaration.layout.childGap = 4;
	return declaration;
}
template <class Context>
void text(Context& context, std::string_view value,
		  Clay_Color color = interface_theme::kTextSecondary) {
	Clay_TextElementConfig config{};
	config.fontSize = 11;
	config.textColor = color;
	config.wrapMode = CLAY_TEXT_WRAP_NONE;
	CLAY_TEXT(context.uiManager.toClayString(value), CLAY_TEXT_CONFIG(config));
}
template <class Context>
void button(Context& context, uint64_t key, std::string label, TimelineCommand command,
			ResourceKey icon_key = {}) {
	context.uiManager.createElement(kDevTimelineButton, Keyed("control", key))
		.setParameters(DevTimelineButtonParameters{std::move(command), std::move(label),
												   context.params.timeline, icon_key})
		.setDevInternalCapture(true)
		.draw();
}

[[nodiscard]] Clay_Color block_color(const TimelineBlockSlice& block, bool ghost) noexcept;
[[nodiscard]] Clay_Color frame_color(uint64_t metric) noexcept;
} // namespace timeline_ui
} // namespace FlowUi::devSystems::interface_elements
#endif
