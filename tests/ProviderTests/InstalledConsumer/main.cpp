#include "FlowUi.hpp"
#include "FlowUi/Public/Core/defaults/FlowUiTheme.hpp"
#include "FlowUi/Public/Core/managers/ActionManager.hpp"
#include "FlowUi/Public/Core/managers/IconManager.hpp"
#include "FlowUi/Public/Core/managers/ThemeManager.hpp"
#include "FlowUi/Public/Core/managers/UiManager.hpp"
#include "FlowUi/Public/Core/managers/FontManager.hpp"
#include "FlowUi/Public/Core/managers/ImageManager.hpp"
#include "FlowUi/Public/Core/managers/InputFieldManager.hpp"
#include "FlowUi/Public/Core/managers/ShortcutManager.hpp"
#include "FlowUi/Public/Core/managers/ViewPortManager.hpp"

#include <concepts>
#include <fstream>
#include <string>
#include <iostream>
#include <string_view>
#include <type_traits>
#include <vector>

namespace {
constexpr FlowUi::ResourceKey installedKey{"installed"};
static_assert(!std::is_constructible_v<FlowUi::AppActionCall, FlowUi::ResourceKey>);
static_assert(installedKey.withDomain(FlowUi::ResourceDomain::Image).value == installedKey.value);
static_assert(installedKey.inWindow(7).value == installedKey.value);
static_assert(!FlowUi::ResourceKey::fromValue(installedKey.value,
											  FlowUi::ResourceKeyFormatVersion + 1));
static_assert(requires(FlowUi::ImageManager & images, FlowUi::ResourceKey key) {
	{ images.getTexture(key) } -> std::same_as<FlowUi::Result<FlowUi::TextureRef>>;
	{
		images.registerImage("installed", std::string_view{"image.png"})
		} -> std::same_as<FlowUi::Result<bool>>;
});
static_assert(requires(FlowUi::IconManager & icons, FlowUi::ResourceKey key) {
	{ icons.textureRef(key) } -> std::same_as<FlowUi::Result<FlowUi::TextureRef>>;
	{
		icons.registerSvg("installed", std::string_view{"<svg/>"})
		} -> std::same_as<FlowUi::Result<bool>>;
});
static_assert(requires(FlowUi::FontManager & fonts, FlowUi::ResourceKey key,
					   const FlowUi::FontFamilyCreateInfo& family) {
	{ fonts.createFamily(key, family) } -> std::same_as<FlowUi::Result<FlowUi::FontFamilyId>>;
	{
		fonts.resolveFont("installed", 700, FlowUi::FontStyle::Italic)
		} -> std::same_as<FlowUi::Result<FlowUi::FontId>>;
});
static_assert(requires(FlowUi::AppActions & actions, FlowUi::ResourceKey key) {
	{ actions.select(key) } -> std::same_as<FlowUi::Result<FlowUi::AppActionCall>>;
	{ actions.isBound("installed") } -> std::same_as<FlowUi::Result<bool>>;
});
static_assert(requires(FlowUi::ShortcutManager & shortcuts, FlowUi::ResourceKey key,
					   FlowUi::ShortcutChord chord, FlowUi::AppActionCall action) {
	{
		shortcuts.registerShortcut("installed", chord, FlowUi::ShortcutScope::Global, 100, action)
		} -> std::same_as<FlowUi::Result<FlowUi::ShortcutId>>;
	{ shortcuts.unregisterShortcut(key) } -> std::same_as<FlowUi::Result<bool>>;
});
static_assert(requires(FlowUi::InputFieldManager & fields, FlowUi::ResourceKey key,
					   const FlowUi::FieldRequest& request) {
	{ fields.requestField(key, request) } -> std::same_as<FlowUi::FieldQueryResult>;
	{ fields.requestField("installed", request) } -> std::same_as<FlowUi::FieldQueryResult>;
});
static_assert(requires(FlowUi::ThemeManager & themes, FlowUi::ResourceKey key) {
	themes.getTheme<FlowUi::FlowUiTheme>(key);
	{ themes.setActiveVariant<FlowUi::FlowUiTheme>("installed") } -> std::same_as<FlowUi::Status>;
});
static_assert(requires(FlowUi::ViewPortManager & viewports, FlowUi::ResourceKey key) {
	{ viewports.getTexture(key) } -> std::same_as<FlowUi::Result<FlowUi::TextureRef>>;
	{ viewports.contains("installed") } -> std::same_as<FlowUi::Result<bool>>;
});

[[nodiscard]] bool verifyInstalledKeys() {
	const std::string runtimeName = "installed";
	if (FlowUi::ResourceKey::fromName(runtimeName) != installedKey)
		return false;
	FlowUi::ActionManager actions;
	bool toggled = false;
	const auto recipe = FlowUi::UiAction(FlowUi::ResourceKey::fromName(std::string{"installed.ui"}),
										 [](bool& target) noexcept { target = !target; });
	const auto call = actions.uiActions().make(recipe, toggled);
	return call && actions.invoke(*call) == FlowUi::ActionInvocationStatus::Invoked && toggled;
}
} // namespace

/** Compile ordinary application templates with no selected-provider declarations available. */
[[nodiscard]] bool exerciseTemplates(FlowUi::ActionManager& actions, FlowUi::ThemeManager& themes,
									 unsigned& invocationCount) {
	const auto action = actions.appActions().bind(
		"providers.installed", [](unsigned* count) { ++*count; },
		&invocationCount);
	if (!action ||
		!themes.registerTheme<FlowUi::FlowUiTheme>("installed", FlowUi::FlowUiTheme::dark()))
		return false;
	return themes.getTheme<FlowUi::FlowUiTheme>("installed") &&
		   themes.getActiveTheme<FlowUi::FlowUiTheme>() &&
		   actions.invoke(*action) == FlowUi::ActionInvocationStatus::Invoked &&
		   invocationCount == 1;
}

int main(int argumentCount, char** arguments) {
	bool live = false;
	std::string_view fontPath;
	for (int argumentIndex = 1; argumentIndex < argumentCount; ++argumentIndex) {
		const std::string_view argument{arguments[argumentIndex]};
		if (argument == "--live")
			live = true;
		else if (argument == "--font" && argumentIndex + 1 < argumentCount)
			fontPath = arguments[++argumentIndex];
		else
			return 1;
	}
	if (!live) {
		if (!verifyInstalledKeys())
			return 7;
		FlowUi::App empty;
		std::cout
			<< "Installed keys and all nine domain signatures linked; direct UI action "
					 "executed without provider headers.\n";
		return 0;
	}
	std::vector<std::byte> bakedFont;
	if (!fontPath.empty()) {
		std::ifstream input(fontPath.data(), std::ios::binary | std::ios::ate);
		if (!input || input.tellg() <= 0)
			return 2;
		bakedFont.resize(static_cast<size_t>(input.tellg()));
		input.seekg(0);
		input.read(reinterpret_cast<char*>(bakedFont.data()),
				   static_cast<std::streamsize>(bakedFont.size()));
		if (!input.good())
			return 2;
	}
	FlowUi::AppConfig configuration;
	configuration.window.width = 400;
	configuration.window.height = 260;
	configuration.resources.use_build_directory = false;
	if (!bakedFont.empty()) {
		configuration.ui.defaultFontFamilyKey = "Installed provider font";
		configuration.ui.defaultFontFamily.faces = {
			FlowUi::FontFaceCreateInfo{.baked_data = bakedFont}};
	}
	unsigned invocationCount = 0;
	auto created = FlowUi::makeApplication(configuration);
	if (!created) {
		std::cerr << "Application initialization failed: "
				  << FlowUi::errorName(created.error().code) << " at "
				  << FlowUi::errorSiteName(created.error().site) << '\n';
		return 3;
	}
	auto application = std::move(*created);
	auto actions = application.actions();
	auto themes = application.themes();
	if (!actions || !themes || !exerciseTemplates(actions->get(), themes->get(), invocationCount))
		return 4;
	FlowUi::TextureRef icon;
#if FLOWUI_INCLUDE_ICON_MANAGER
	auto icons = application.icons();
	if (!icons)
		return 5;
	const auto registered = icons->get().registerSvg(
		"installed.svg",
		R"(<svg xmlns="http://www.w3.org/2000/svg" width="8" height="4"><rect width="8" height="4" fill="#1177dd"/></svg>)");
	if (!registered || !*registered)
		return 5;
	auto reference = icons->get().textureRef("installed.svg");
	if (!reference)
		return 5;
	icon = *reference;
#endif
	for (unsigned frameIndex = 0; frameIndex < 3; ++frameIndex) {
		if (!application.pollEvents() || !application.beginFrame())
			return 6;
		auto ui = application.ui();
		if (!ui)
			return 6;
		CLAY(CLAY_ID("Installed provider surface"),
			 {.layout = {
				  .sizing = {.width = CLAY_SIZING_FIXED(360), .height = CLAY_SIZING_FIXED(220)},
				  .layoutDirection = CLAY_TOP_TO_BOTTOM}}) {
			CLAY_TEXT(
				CLAY_STRING("Installed providers AV"),
				CLAY_TEXT_CONFIG({.textColor = {255, 255, 255, 255}, .fontId = 0, .fontSize = 18}));
#if FLOWUI_INCLUDE_ICON_MANAGER
			CLAY(CLAY_ID("Installed provider icon"),
				 {.layout = {.sizing = {.width = CLAY_SIZING_FIXED(64),
										.height = CLAY_SIZING_FIXED(32)}},
				  .image = {.imageData = ui->get().imageData(icon)}}) {}
#endif
		}
		if (!application.endFrame() || !application.drawFrame())
			return 6;
	}
	std::cout << "Relocated installed application exercised action/theme templates, text/icon "
				 "rendering and three Vulkan frames.\n";
	return 0;
}
