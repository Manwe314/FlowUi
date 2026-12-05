#include "TestHarness.hpp"

#include <functional>
#include <memory>
#include <string>
#include <type_traits>

#include "FlowUi/Public/Core/application/Flow.hpp"
#if FLOW_UI_DEV_MODE
#include "devSystems/devInterface/Permanents/Backend/DevInterfaceState.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevContent.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevContentAreas.hpp"
#include "devSystems/devInterface/Inspect/Selector/DevInspectSelector.hpp"
#include "devSystems/devInterface/Inspect/Workbench/DevInspectWorkbench.hpp"
#include "devSystems/devInterface/Inspect/Inspector/DevInspectInspector.hpp"
#include "devSystems/devInterface/Performance/Selector/DevPerformanceSelector.hpp"
#include "devSystems/devInterface/Performance/Workbench/DevPerformanceWorkbench.hpp"
#include "devSystems/devInterface/Performance/Inspector/DevPerformanceInspector.hpp"
#include "devSystems/devInterface/Memory/Selector/DevMemorySelector.hpp"
#include "devSystems/devInterface/Memory/Workbench/DevMemoryWorkbench.hpp"
#include "devSystems/devInterface/Memory/Inspector/DevMemoryInspector.hpp"
#include "devSystems/devInterface/Diagnostics/Selector/DevDiagnosticsSelector.hpp"
#include "devSystems/devInterface/Diagnostics/Workbench/DevDiagnosticsWorkbench.hpp"
#include "devSystems/devInterface/Diagnostics/Inspector/DevDiagnosticsInspector.hpp"
#include "devSystems/devInterface/Changes/Selector/DevChangesSelector.hpp"
#include "devSystems/devInterface/Changes/Workbench/DevChangesWorkbench.hpp"
#include "devSystems/devInterface/Changes/Inspector/DevChangesInspector.hpp"
#include "devSystems/devInterface/Catalogue/Selector/DevCatalogueSelector.hpp"
#include "devSystems/devInterface/Catalogue/Workbench/DevCatalogueWorkbench.hpp"
#include "devSystems/devInterface/Catalogue/Inspector/DevCatalogueInspector.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevContentHeader.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevInterface.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevInterfaceFooter.hpp"
#include "devSystems/devInterface/Permanents/Elements/DevInterfaceHeader.hpp"
#endif

namespace {

struct WindowElementParams {
	std::string label;
};

struct WindowElement {
	using Parameters = WindowElementParams;
	using BuildContext = FlowUi::ElementBuildContext<WindowElement>;
	using InteractionContext = FlowUi::ElementInteractionContext<WindowElement>;
	static constexpr FlowUi::FlowDefinitionID definitionId =
		FlowUi::DefinitionID("tests.multi_window.element");

	static void buildElement(BuildContext&) {}
};

inline constexpr WindowElement kWindowElement{};

void instantiateDeclarativeOverloads(FlowUi::App& app) {
	(void)app.createWindow(
		FlowUi::WindowConfigOverrides{}, kWindowElement,
		WindowElementParams{.label = "value"});
	(void)app.createWindow(
		FlowUi::WindowConfigOverrides{}, kWindowElement,
		std::function<void(FlowUi::ElementBuilder<WindowElement>&, FlowUi::WindowId)>{
			[](FlowUi::ElementBuilder<WindowElement>& builder, FlowUi::WindowId) {
				builder.setParameters(WindowElementParams{.label = "configured"});
			}});
	(void)app.createWindowWithState(
		FlowUi::WindowConfigOverrides{}, kWindowElement,
		std::make_shared<WindowElementParams>());
}

void testPublicSurface() {
	using FlowUi::App;
	using FlowUi::Result;
	using FlowUi::Status;
	using FlowUi::WindowConfigOverrides;
	using FlowUi::WindowId;

	static_assert(std::is_same_v<
		decltype(static_cast<Result<WindowId> (App::*)() noexcept>(&App::createWindowLikeMain)),
		Result<WindowId> (App::*)() noexcept>);
	static_assert(std::is_same_v<
		decltype(static_cast<Result<WindowId> (App::*)(const WindowConfigOverrides&) noexcept>(&App::createWindow)),
		Result<WindowId> (App::*)(const WindowConfigOverrides&) noexcept>);
	static_assert(std::is_same_v<
		decltype(static_cast<Result<WindowId> (App::*)(std::string_view, int, int) noexcept>(&App::createWindow)),
		Result<WindowId> (App::*)(std::string_view, int, int) noexcept>);
	static_assert(std::is_same_v<
		decltype(static_cast<Status (App::*)(WindowId, const FlowUi::UiBuildCallback&, FlowUi::ManagedWindowFlags) noexcept>(
			&App::setWindowUiCallback)),
		Status (App::*)(WindowId, const FlowUi::UiBuildCallback&, FlowUi::ManagedWindowFlags) noexcept>);
	static_assert(std::is_same_v<decltype(&App::dispatchManagedWindows), Status (App::*)() noexcept>);
	static_assert(noexcept(std::declval<FlowUi::UiManager&>().inputFields()));
	static_assert(noexcept(std::declval<const FlowUi::UiManager&>().shortcuts()));
	static_assert(noexcept(std::declval<FlowUi::UiManager&>().popups()));
	static_assert(noexcept(FlowUi::Font::FontVariantData::kerningKey(0u, 0u)));
	static_assert(noexcept(std::declval<const FlowUi::Font::FontFaceData&>().defaultVariant()));
	static_assert(noexcept(std::declval<App&>().ui(FlowUi::InvalidWindowId)));
	static_assert(!noexcept(std::declval<FlowUi::UiManager&>().toClayString(std::string_view{})));
	static_assert(
		noexcept(std::declval<const FlowUi::ImageManager&>().getTexture(FlowUi::ResourceKey{})));
#if FLOWUI_PUBLIC_VULKAN_INTEROP
	static_assert(noexcept(std::declval<const FlowUi::ViewPort&>().getKey()));
	static_assert(noexcept(std::declval<const FlowUi::ViewPort&>().getSize()));
	static_assert(noexcept(std::declval<const FlowUi::ViewPort&>().textureRef()));
#endif

	WindowConfigOverrides overrides{};
	FLOWUI_CHECK(!overrides.width.has_value());
	FLOWUI_CHECK(!overrides.title.has_value());
	FLOWUI_CHECK(FlowUi::describeError(FlowUi::ErrorCode::UiBuildCallbackFailed).impact ==
		FlowUi::ErrorImpact::FrameCanceled);
#if FLOW_UI_DEV_MODE
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevInterface>);
	static_assert(!FlowUi::HasState<FlowUi::devSystems::interface_elements::DevInterface>);
	static_assert(
		std::same_as<decltype(FlowUi::devSystems::interface_elements::DevInterfaceParameters{}
								  .interface_state),
					 FlowUi::devSystems::DevInterfaceState*>);
	static_assert(std::same_as<
		FlowUi::ParametersOf<FlowUi::devSystems::interface_elements::DevInterface>,
		FlowUi::devSystems::interface_elements::DevInterfaceParameters>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevInterfaceHeader>);
	static_assert(FlowUi::ConstructibleFlowElement<
		FlowUi::devSystems::interface_elements::DevContent>);
	static_assert(!FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevContent>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevSelectorArea>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevWorkbenchArea>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevInspectorArea>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevInspectSelector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevInspectWorkbench>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevInspectInspector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevPerformanceSelector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevPerformanceWorkbench>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevPerformanceInspector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevMemorySelector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevMemoryWorkbench>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevMemoryInspector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevDiagnosticsSelector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevDiagnosticsWorkbench>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevDiagnosticsInspector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevChangesSelector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevChangesWorkbench>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevChangesInspector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevCatalogueSelector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevCatalogueWorkbench>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevCatalogueInspector>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevContentHeader>);
	static_assert(std::same_as<
		FlowUi::ParametersOf<FlowUi::devSystems::interface_elements::DevContentHeader>,
		FlowUi::devSystems::interface_elements::DevContentHeaderParameters>);
	static_assert(std::same_as<
		FlowUi::ParametersOf<FlowUi::devSystems::interface_elements::DevInterfaceHeader>,
		FlowUi::devSystems::interface_elements::DevInterfaceHeaderParameters>);
	static_assert(FlowUi::DrawableFlowElement<
		FlowUi::devSystems::interface_elements::DevInterfaceFooter>);
	static_assert(FlowUi::HasResources<
		FlowUi::devSystems::interface_elements::DevInterfaceFooter>);
	static_assert(std::same_as<
		FlowUi::ParametersOf<FlowUi::devSystems::interface_elements::DevInterfaceFooter>,
		FlowUi::devSystems::interface_elements::DevInterfaceFooterParameters>);
	static_assert(std::same_as<
		decltype(std::declval<const App&>().devWindowSnapshot()),
		FlowUi::Result<std::vector<FlowUi::DevWindowInfo>>>);
	static_assert(std::same_as<
		decltype(std::declval<FlowUi::AppConfig&>().dev.monitoring.timing),
		FlowUi::devSystems::DevTimingConfig>);
	static_assert(std::same_as<
		decltype(std::declval<FlowUi::AppConfig&>().dev.monitoring.memory),
		FlowUi::devSystems::DevMemoryConfig>);
	static_assert(std::same_as<
		decltype(std::declval<FlowUi::AppConfig&>().dev.monitoring.errors),
		FlowUi::devSystems::DevErrorConfig>);
	static_assert(std::same_as<
		decltype(std::declval<FlowUi::AppConfig&>().dev.tooling.treeCapture),
		FlowUi::devSystems::tooling::DevTreeCaptureConfig>);
#endif
	(void)&instantiateDeclarativeOverloads;
}

} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("Phase 1 multi-window convenience API contract", testPublicSurface);
	return runner.finish();
}
