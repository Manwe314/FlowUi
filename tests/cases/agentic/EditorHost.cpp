#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "apps/editor/Editor.hpp"
#include "devSystems/DevApplication.hpp"
#include "devSystems/devTooling/catalogue/DevElementPreviews.hpp"

#include <filesystem>
#include <iostream>

namespace {
using namespace FlowUi;
using namespace verification::editor;
namespace agentic = devSystems::agentic;
using Progress = agentic::AgenticScenarioProgress;
using Context = agentic::AgenticScenarioContext;
using agentic::Json;

template <class Function>
[[nodiscard]] Result<Progress> scenarioStep(Function&& function) noexcept {
	try {
		return function();
	} catch (const FlowUiException& error) {
		return unexpectedError(error.error());
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::AgenticScenario));
	}
}

#include "CatalogueScenario.hpp"

struct Alias {
	std::optional<agentic::AgenticResolvedInteractionTarget> previous;
	std::string_view targetId;
	GlobalFlowID identity;
	FlowDefinitionID definition;
	std::uint64_t revision = 0;
};

struct EditorState {
	std::array<Alias, 3> aliases{{{{}, "editor.activate", activateId, FSEL::Button::definitionId},
								  {{}, "editor.navigate", navigateId, FSEL::Button::definitionId},
								  {{}, "editor.body", bodyId, FSEL::TextArea::definitionId}}};
	Editor editor{1000};
	CatalogueState catalogue;
#if !FLOWUI_CONFIG_DEV_CAPTURE_CLAY
	Clay_Context* mainClayContext = nullptr;
#endif
};

[[nodiscard]] Json snapshot(const Editor& editor) {
	return Json::make_object({{"activations", agentic::decimal(editor.activations)},
							  {"writing", editor.writing},
							  {"body", editor.body},
							  {"focused", editor.bodyHasFocus},
							  {"selection", editor.bodySelection},
							  {"selected", agentic::decimal(editor.selected)}});
}

#include "Targets.hpp"

[[nodiscard]] Status registerEditor(AppService& app, EditorState& state) {
	auto& workflow = ValueOrThrow(devSystems::agentic_workflow(app)).get();
	auto runtime = workflow.interaction_runtime();
	if (!runtime)
		return unexpectedError(runtime.error());

	agentic::AgenticActionDeclaration read;
	read.action_id = "editor.observe";
	read.description = "Read the document and control state at a safe point.";
	read.mutating = false;
	agentic::AgenticActionAdapter adapter;
	adapter.decode_arguments = [](const Json& arguments) -> Result<Json> {
		if (arguments.kind != Json::Kind::object || !arguments.object.empty())
			return unexpectedError(agentic::agentic_error(agentic::AgenticError::invalid_request));
		return arguments;
	};
	adapter.invoke = [&state](AppService&, const agentic::AgenticActionInvocation&,
							  const Json&) -> Result<agentic::AgenticActionReceipt> {
		agentic::AgenticActionReceipt receipt;
		receipt.completed = receipt.completion_succeeded = true;
		receipt.result = snapshot(state.editor);
		return receipt;
	};
	if (auto status = (*runtime)->actions().register_action(std::move(read), std::move(adapter));
		!status)
		return status;

	agentic::AgenticScenario scenario;
	auto& descriptor = scenario.descriptor;
	descriptor.scenario_id = "editor.ready";
	descriptor.revision = "1";
	descriptor.fixture_id = "editor-1000-v1";
	descriptor.digest = "sha256:" + agentic::sha256("editor.ready:editor-1000-v1:seed17");
	descriptor.description =
		"Verify record identities and the first visible controls of the editor.";
	descriptor.seed = 17;
	descriptor.assertions =
		Json::make_array({Json::make_object({{"id", "record_identity"}, {"expected", true}}),
						  Json::make_object({{"id", "visible_controls"}, {"expected", true}})});
	scenario.setup = [&state](const Context& context) -> Result<Progress> {
		if (!context.application || context.seed != 17)
			return unexpectedError(agentic::agentic_error(agentic::AgenticError::invalid_request));
		return state.editor.builds >= 2 ? Progress::complete : Progress::pending;
	};
	scenario.step = [&state](const Context&) -> Result<Progress> {
		return state.editor.pending.empty() ? Progress::complete : Progress::pending;
	};
	scenario.verify = [&state](const Context& context) {
		return scenarioStep([&]() -> Result<Progress> {
			const auto& ui = ValueOrThrow(devSystems::devUi(*context.application,
															context.application->mainWindowId()))
								 .get();
			const auto& tree = ui.devTreeSnapshot();
			const auto& editor = state.editor;
			const bool records = editor.records.size() == 1000 && editor.selected == 42 &&
								 editor.records[0].id == 42 && editor.records[0].title == "Beta" &&
								 editor.records[1].id == 43 && editor.records[1].title == "Gamma";
			const bool controls = state.aliases[0].previous && state.aliases[1].previous;
			for (const auto& [id, passed] :
				 {std::pair{"record_identity", records}, std::pair{"visible_controls", controls}}) {
				agentic::AgenticScenarioAction assertion;
				assertion.name = id;
				assertion.target = "editor";
				assertion.assertion = true;
				assertion.passed = passed;
				assertion.state_revision = tree.generation;
				assertion.arguments = Json::make_object({{"expected", true}, {"observed", passed}});
				if (auto status = context.record_action(assertion); !status)
					return unexpectedError(status.error());
			}
			return Progress::complete;
		});
	};
	scenario.cleanup = [&state](const Context&) -> Result<Progress> {
		if (!state.editor.pending.empty())
			return unexpectedError(agentic::agentic_error(agentic::AgenticError::incomplete));
		return Progress::complete;
	};
	if (auto status = workflow.register_scenario(std::move(scenario)); !status)
		return status;
	return registerCatalogue(app, state.catalogue);
}
} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount != 3 || std::string_view(arguments[1]) != "--agentic-store" || !*arguments[2])
		return 2;
	static EditorState state;
	state.editor.selected = 42;
	static AppConfig config;
	config.window.title = "FlowUi editor verification";
	config.window.width = 1100;
	config.window.height = 720;
	config.dev.enabled = true;
	config.dev.excludeInternalDevElementsFromCapture = false;
	config.renderer.presentMode = PresentMode::Immediate;
	auto& workflow = config.agentic_workflow;
	workflow.application_id = "flowui.tests.editor";
	workflow.application_revision = FLOWUI_AGENTIC_APP_REVISION;
	workflow.store_path = arguments[2];
	workflow.enabled = workflow.local_attachment_enabled = true;
	workflow.input_control_enabled = workflow.visual_capture_enabled =
		workflow.action_control_enabled = true;
	const auto setup = [](AppService& app) -> Status {
		devSystems::tooling::register_element_catalogue(
			ValueOrThrow(devSystems::devTooling(app)).get().schemas(), "FSEL",
			ElementSet<FSEL::Box, FSEL::Button, FSEL::TextArea, FSEL::TextInput>{}, true);
		if (auto status = registerEditor(app, state); !status)
			return status;
#if !FLOWUI_CONFIG_DEV_CAPTURE_CLAY
		static Clay_Context* layoutContext = nullptr;
#endif
		return FlowUi::detail::RuntimeTestAccess::setFrameObservers(
			app,
#if !FLOWUI_CONFIG_DEV_CAPTURE_CLAY
			[](AppService&, WindowId) -> Status {
				layoutContext = Clay_GetCurrentContext();
				return {};
			},
#else
			{},
#endif
			[](AppService& application, WindowId window) -> Status {
				if (window == application.mainWindowId()) {
					std::error_code error;
					if (std::filesystem::exists("stop", error))
						return application.requestStop();
#if !FLOWUI_CONFIG_DEV_CAPTURE_CLAY
					state.mainClayContext = layoutContext;
#endif
					return publishTargets(application, state, config.ui.uiScale);
				}
#if !FLOWUI_CONFIG_DEV_CAPTURE_CLAY
				return observeCatalogue(application, state.catalogue, window, layoutContext);
#else
				return {};
#endif
			});
	};
	const auto outcome = FlowUi::run(
		config, [](AppService& app, UiManager& ui) { return state.editor.build(app, ui); }, setup);
	const auto* completed = std::get_if<RunCompleted>(&outcome);
	if (completed && completed->terminalStatus)
		return 0;
	const auto* rejected = std::get_if<RunRejected>(&outcome);
	if (rejected || completed) {
		const auto error = rejected ? rejected->error : completed->terminalStatus.error();
		std::cerr << errorName(error.code) << " at " << errorSiteName(error.site) << '\n';
	}
	return 1;
}
