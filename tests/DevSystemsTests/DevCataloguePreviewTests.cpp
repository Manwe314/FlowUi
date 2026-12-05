#include "../TestHarness.hpp"
#ifdef NDEBUG
#undef NDEBUG
#endif
#include "devSystems/devInterface/Catalogue/Workbench/DevCatalogueWorkbench.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp"
#include "devSystems/devTooling/catalogue/DevElementPreviews.hpp"
#include "FlowUi/Public/Core/managers/IconManager.hpp"
#include <cassert>
#include <memory>

namespace {
struct NoncopyableParameters {
	std::unique_ptr<int> value = std::make_unique<int>(7);
};
struct DefaultProbe {
	using Parameters = NoncopyableParameters;
	static constexpr FlowUi::FlowDefinitionID definitionId =
		FlowUi::DefinitionID("catalogue.test.noncopyable");
	static inline unsigned builds = 0;
	static void buildElement(FlowUi::ElementBuildContext<DefaultProbe>& context) {
		builds += static_cast<unsigned>(*context.params.value);
	}
};
struct ConstructProbe {
	static constexpr FlowUi::FlowDefinitionID definitionId =
		FlowUi::DefinitionID("catalogue.test.construct");
	static Clay_ElementDeclaration constructElement(FlowUi::ElementBuildContext<ConstructProbe>&) {
		return Clay_ElementDeclaration{
			.layout = {.sizing = {CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20)}}};
	}
};
struct ColorTheme {
	float value = 1;
};
struct SpacingTheme {
	float value = 2;
};

struct NestedProbe {
	static constexpr auto definitionId = FlowUi::DefinitionID("catalogue.test.nested");
	static inline unsigned logic_calls = 0;
	static void runLogic(FlowUi::ElementInteractionContext<NestedProbe>&) { ++logic_calls; }
	static void buildElement(FlowUi::ElementBuildContext<NestedProbe>& context) {
		CLAY(context.clayID(),
			 Clay_ElementDeclaration{
				 .layout = {.sizing = {CLAY_SIZING_FIXED(20), CLAY_SIZING_FIXED(20)}}}) {}
	}
};
struct ParentProbe {
	static constexpr auto definitionId = FlowUi::DefinitionID("catalogue.test.parent");
	static inline unsigned logic_calls = 0;
	static void runLogic(FlowUi::ElementInteractionContext<ParentProbe>&) { ++logic_calls; }
	static void buildElement(FlowUi::ElementBuildContext<ParentProbe>& context) {
		CLAY(context.clayID(),
			 Clay_ElementDeclaration{
				 .layout = {.sizing = {CLAY_SIZING_FIXED(30), CLAY_SIZING_FIXED(30)}}}) {
			context.uiManager.createElement(NestedProbe{}, "child").draw();
		}
	}
};

template <class Theme>
[[nodiscard]] FlowUi::ThemeManager::DevThemePayloadView payload(const Theme& theme) noexcept {
	return {
		.type = FlowUi::detail::typeHash<Theme>(), .payload = &theme, .payloadSize = sizeof(Theme)};
}

void registration_preserves_admission_and_noncopyable_defaults() {
	FlowUi::devSystems::tooling::DevSchemaRegistry schemas;
	schemas.registerElementPreview<DefaultProbe>();
	assert(schemas.elementPreviews().size() == 1);
	assert(!schemas.elementPreviews().front().admitted);
	const auto discovery_revision = schemas.previewRevision();
	FlowUi::devSystems::tooling::register_element_catalogue(
		schemas, "Custom set", FlowUi::ElementSet<DefaultProbe, ConstructProbe>{}, true);
	assert(schemas.elementPreviews().size() == 2);
	assert(schemas.previewRevision() > discovery_revision);
	assert(schemas.elementPreviews().front().admitted);
	assert(schemas.elementPreviews().front().has_draw);
	assert(!schemas.elementPreviews().front().has_construct);
	assert(schemas.elementPreviews().back().has_construct);
	assert(!schemas.elementPreviews().back().has_draw);
	const auto admitted_revision = schemas.previewRevision();
	schemas.registerElementPreview<DefaultProbe>();
	assert(schemas.elementPreviews().front().admitted);
	assert(schemas.previewRevision() == admitted_revision);
	assert(DefaultProbe::builds == 0);
	assert(schemas.publishPendingAtSafePoint());
	assert(schemas.view()->findElement(DefaultProbe::definitionId));
}

void theme_and_passive_scopes_restore_nested_resolution(FlowUi::UiManager& ui) {
	const ColorTheme outer{11}, inner{22};
	const SpacingTheme spacing{33};
	assert(!ui.isDevPassivePreview());
	{
		const FlowUi::UiManager::DevThemeScope outer_scope(ui, payload(outer));
		const FlowUi::UiManager::DevPassivePreviewScope passive(ui);
		assert(ui.isDevPassivePreview());
		assert(ui.isDevInternalScope());
		assert(&::FlowUi::test::requireValue(ui.theme<ColorTheme>()).get() == &outer);
		{
			const FlowUi::UiManager::DevThemeScope inner_scope(ui, payload(inner));
			const FlowUi::UiManager::DevThemeScope other_type(ui, payload(spacing));
			const FlowUi::UiManager::DevPassivePreviewScope nested(ui);
			assert(&::FlowUi::test::requireValue(ui.theme<ColorTheme>()).get() == &inner);
			assert(&::FlowUi::test::requireValue(ui.theme<SpacingTheme>()).get() == &spacing);
		}
		assert(&::FlowUi::test::requireValue(ui.theme<ColorTheme>()).get() == &outer);
		assert(ui.isDevPassivePreview());
	}
	assert(!ui.isDevPassivePreview());
	assert(!ui.isDevInternalScope());
}

void verify_live_preview_scopes() {
	FlowUi::AppConfig config;
	config.window.title = "Catalogue passive preview verification";
	config.window.width = 320;
	config.window.height = 240;
	auto app = ::FlowUi::test::requireValue(FlowUi::makeApplication(config));
	assert(::FlowUi::test::requireValue(app.themes()).get().registerTheme(ColorTheme{1}));
	theme_and_passive_scopes_restore_nested_resolution(::FlowUi::test::requireValue(app.ui()).get());
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.ui()).get().theme<ColorTheme>()).get().value == 1);
	assert(::FlowUi::test::requireValue(::FlowUi::test::requireValue(app.themes()).get().getActiveTheme<ColorTheme>()).get().value == 1);
#if FLOWUI_INCLUDE_ICON_MANAGER
	assert(!::FlowUi::test::requireValue(app.icons()).get().devRasterize("", 16, 16));
	assert(!::FlowUi::test::requireValue(app.icons()).get().devRasterize("catalogue-test/unregistered", 16, 16));
	constexpr std::string_view icon_name = "catalogue-test/logical-icon";
	constexpr FlowUi::ResourceKey icon_key{"catalogue-test/logical-icon"};
	assert(::FlowUi::test::requireValue(app.icons()).get().registerSvg(
		icon_key,
		R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><rect width="16" height="16" fill="#ef8530"/></svg>)"));
	const auto existing =
		::FlowUi::test::requireValue(app.icons()).get().devRasterize(icon_key, 16, 16);
	assert(existing && existing->newlyRasterized);
	const auto reused =
		::FlowUi::test::requireValue(app.icons()).get().devRasterize(icon_key, 16, 16);
	assert(reused && !reused->newlyRasterized && reused->texture == existing->texture);
	FlowUi::devSystems::DevInterfaceState interface_state;
	FlowUi::devSystems::service_catalogue(app, interface_state, true);
	auto& catalogue = interface_state.catalogue;
	const auto find_icon = [&]() {
		return std::ranges::find(catalogue.assets, icon_name,
								 &FlowUi::devSystems::DevCatalogueAsset::name);
	};
	assert(find_icon() != catalogue.assets.end());
	const auto identity = find_icon()->identity;
	FlowUi::devSystems::select_catalogue_asset(catalogue, identity);
	assert(catalogue.preview_rasters.empty() && find_icon()->icons.size() == 1);
	catalogue.pending = FlowUi::devSystems::DevCatalogueCommand::RasterizeIcon;
	catalogue.pending_identity = identity;
	catalogue.pending_size = 24;
	FlowUi::devSystems::service_catalogue(app, interface_state, true);
	assert(catalogue.preview_rasters.size() == 1 && find_icon()->icons.size() == 2);
	const auto preview = catalogue.preview_rasters.front().texture;
	catalogue.pending = FlowUi::devSystems::DevCatalogueCommand::RasterizeIcon;
	catalogue.pending_size = 16;
	FlowUi::devSystems::service_catalogue(app, interface_state, true);
	assert(catalogue.preview_rasters.size() == 1);
	catalogue.pending = FlowUi::devSystems::DevCatalogueCommand::RemovePreviewRasters;
	catalogue.pending_identity = 0;
	FlowUi::devSystems::service_catalogue(app, interface_state, true);
	assert(catalogue.preview_rasters.empty() && find_icon()->icons.size() == 1);
	assert(find_icon()->icons.front().atlasTexture == existing->texture);
	assert(::FlowUi::test::requireValue(
		::FlowUi::test::requireValue(app.icons()).get().contains(icon_key)));
	const auto already_removed = ::FlowUi::test::requireValue(app.icons()).get().devRemoveRaster(preview);
	assert(already_removed && !*already_removed);
	const auto replacement =
		::FlowUi::test::requireValue(app.icons()).get().devRasterize(icon_key, 24, 24);
	assert(replacement && replacement->newlyRasterized && replacement->texture != preview);
	const auto stale_removal = ::FlowUi::test::requireValue(app.icons()).get().devRemoveRaster(preview);
	assert(stale_removal && !*stale_removal);
	const auto removed_replacement = ::FlowUi::test::requireValue(app.icons()).get().devRemoveRaster(replacement->texture);
	assert(removed_replacement && *removed_replacement);
#endif
	assert(app.beginFrame());
	::FlowUi::test::requireValue(app.ui()).get().createElement(ParentProbe{}, "normal").draw();
	assert(ParentProbe::logic_calls == 1 && NestedProbe::logic_calls == 1);
	{
		const FlowUi::UiManager::DevPassivePreviewScope passive(::FlowUi::test::requireValue(app.ui()).get());
		::FlowUi::test::requireValue(app.ui()).get().createElement(ParentProbe{}, "passive").draw();
	}
	assert(ParentProbe::logic_calls == 1 && NestedProbe::logic_calls == 1);
	assert(app.endFrame());
	assert(app.drawFrame());
}

#if FLOWUI_INCLUDE_ICON_MANAGER
void verify_cached_raster_layout() {
	using namespace FlowUi;
	using namespace FlowUi::devSystems;
	using namespace FlowUi::devSystems::interface_elements;
	AppConfig configuration{};
	configuration.window.title = "Catalogue cached raster layout verification";
	configuration.window.width = 600;
	configuration.window.height = 720;
	auto app = ::FlowUi::test::requireValue(makeApplication(configuration));
	constexpr std::string_view icon_name = "catalogue-test/responsive-cached-sizes";
	constexpr ResourceKey icon_key{"catalogue-test/responsive-cached-sizes"};
	assert(::FlowUi::test::requireValue(app.icons()).get().registerSvg(
		icon_key,
		R"(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16"><rect width="16" height="16" fill="#ef8530"/></svg>)"));
	for (const uint32_t size : {12, 16, 20, 24, 32, 40, 48, 56, 64})
		assert(::FlowUi::test::requireValue(app.icons()).get().devRasterize(icon_key, size, size));
	DevInterfaceState session{};
	service_catalogue(app, session, true);
	const auto selected =
		std::ranges::find(session.catalogue.assets, icon_name, &DevCatalogueAsset::name);
	assert(selected != session.catalogue.assets.end() && selected->icons.size() == 9);
	select_catalogue_asset(session.catalogue, selected->identity);
	constexpr auto workbench = Global<kDevCatalogueWorkbench>("catalogue.cached-raster.regression");
	const auto owner = FlowElementID{workbench.value};
	const auto named_bounds = [&](LocalElementName name) {
		return Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(::FlowUi::detail::element_id::resolveLocal(
			owner, DevCatalogueWorkbench::definitionId, name.token)));
	};
	const auto draw = [&](float host_width) {
		for (unsigned frame = 0; frame < 3; ++frame) {
			assert(app.beginFrame());
			Clay_ElementDeclaration root{};
			root.layout.sizing = {CLAY_SIZING_FIXED(host_width), CLAY_SIZING_FIXED(600)};
			root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
			CLAY(CLAY_ID("cached-raster-regression-host"), root)
			::FlowUi::test::requireValue(app.ui()).get()
				.createElement(kDevCatalogueWorkbench, workbench)
				.setParameters({&app, &session})
				.draw();
			assert(app.endFrame());
			assert(app.drawFrame());
		}
		const auto host = Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(owner));
		const auto toolbar = named_bounds(LocalElementName{"cached-raster-toolbar"});
		const auto canvas = named_bounds(LocalElementName{"asset-canvas"});
		const auto content = named_bounds(LocalElementName{"focused-scroll"});
		assert(host.found && toolbar.found && canvas.found && content.found);
		for (const auto name :
			 {LocalElementName{"fit"}, LocalElementName{"native"}, LocalElementName{"background"},
			  LocalElementName{"raster-step"}, LocalElementName{"icon-tint"}}) {
			const auto identity = ::FlowUi::detail::element_id::resolveLocal(
				owner, diagnostics_ui::Control::definitionId, name.token);
			const auto control = Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(identity));
			assert(control.found && control.boundingBox.x >= host.boundingBox.x);
			assert(control.boundingBox.x + control.boundingBox.width <=
				   host.boundingBox.x + host.boundingBox.width);
			assert(control.boundingBox.y + control.boundingBox.height <= content.boundingBox.y);
		}
		std::vector<float> row_positions;
		row_positions.reserve(selected->icons.size());
		for (const auto& raster : selected->icons) {
			const auto identity = ::FlowUi::detail::element_id::resolveLocal(
				owner, diagnostics_ui::Control::definitionId,
				Keyed("cached-raster-choice", raster.atlasTexture.packed()).token);
			const auto choice = Clay_GetElementData(::FlowUi::test::requireValue(app.ui()).get().toClayEID(identity));
			assert(choice.found);
			assert(choice.boundingBox.x >= host.boundingBox.x);
			assert(choice.boundingBox.x + choice.boundingBox.width <=
				   host.boundingBox.x + host.boundingBox.width);
			assert(choice.boundingBox.y >= toolbar.boundingBox.y);
			assert(choice.boundingBox.y + choice.boundingBox.height <=
				   toolbar.boundingBox.y + toolbar.boundingBox.height);
			if (std::ranges::find(row_positions, choice.boundingBox.y) == row_positions.end())
				row_positions.emplace_back(choice.boundingBox.y);
		}
		assert(canvas.boundingBox.y >= toolbar.boundingBox.y + toolbar.boundingBox.height);
		assert(canvas.boundingBox.y + canvas.boundingBox.height <=
			   content.boundingBox.y + content.boundingBox.height);
		return std::pair{row_positions.size(), canvas.boundingBox.height};
	};
	const auto narrow = draw(320);
	const auto wide = draw(560);
	assert(narrow.first > 1 && wide.first < narrow.first);
	assert(wide.second > narrow.second);
}
#endif
} // namespace
int main(int argument_count, char**) {
	registration_preserves_admission_and_noncopyable_defaults();
	if (argument_count > 1) {
		verify_live_preview_scopes();
#if FLOWUI_INCLUDE_ICON_MANAGER
		verify_cached_raster_layout();
#endif
	}
}
