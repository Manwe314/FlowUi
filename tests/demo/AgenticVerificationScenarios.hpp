#include "../TestHarness.hpp"
#pragma once

#if FLOW_UI_AGENTIC_WORKFLOW && FLOW_UI_DEV_MODE

/* Resettable developer-window fixture. The declared precondition is a closed interface. */
struct DemoAgenticVerificationHarness {
	std::string click_job_id;
	std::string cleanup_job_id;
	std::uint64_t opening_frame = 0;
	WindowId interface_window = InvalidWindowId;
	bool opening_requested = false;
	bool closing_requested = false;
#if !FLOW_UI_DEV_CAPTURE_CLAY
	Clay_Context* interfaceClayContext = nullptr;
	std::uint64_t capturedWindowFrame = 0;
#endif
};

/* Resolve the developer window through application metadata, without assuming an identity. */
[[nodiscard]] WindowId demo_agentic_interface_window(const AppService& application) {
	for (const auto& window : ::FlowUi::test::requireValue(devSystems::devWindowSnapshot(application)))
		if (window.title == "FlowUi Developer Interface")
			return window.id;
	return InvalidWindowId;
}

#if !FLOW_UI_DEV_CAPTURE_CLAY
/* Publish the developer window's Clay context after its presentation handoff.
 * Verify that both unique header roots belong to the completed layout. */
[[nodiscard]] Status
observe_demo_agentic_verification_window(AppService& application,
										 DemoAgenticVerificationHarness& harness, WindowId window,
										 Clay_Context* context) noexcept {
	try {
		if (window != demo_agentic_interface_window(application))
			return {};
		harness.interfaceClayContext = nullptr;
		harness.capturedWindowFrame = 0;
		for (const auto& observed : ::FlowUi::test::requireValue(devSystems::devWindowSnapshot(application)))
			if (observed.id != application.mainWindowId() && observed.id != window)
				return unexpectedError(agentic::agentic_error(agentic::AgenticError::unavailable));
		const auto& ui = ::FlowUi::test::requireValue(devSystems::devUi(application, window)).get();
		const auto& tree = ui.devTreeSnapshot();
		if (!tree.frameNumber || tree.frameNumber != ui.dev_completed_window_frame() ||
			tree.app_tick != ui.dev_completed_app_tick())
			return {};
		std::array<std::uint32_t, 2> headerRoots{};
		for (const auto& node : tree.flow.nodes) {
			if (node.definition != FSEL::RadioChoice::definitionId)
				continue;
			const auto name = tree.string(node.debugName);
			for (std::size_t header = 0; header < headerRoots.size(); ++header) {
				const auto suffix = header == 0 ? "/tab-catalogue" : "/tab-inspect";
				if (!name.ends_with(suffix))
					continue;
				if (headerRoots[header])
					return unexpectedError(
						agentic::agentic_error(agentic::AgenticError::invalid_request));
				headerRoots[header] = node.expectedClayId;
			}
		}
		if (!context || !headerRoots[0] || !headerRoots[1])
			return {};
		struct ContextScope {
			Clay_Context* previous = Clay_GetCurrentContext();
			~ContextScope() noexcept { Clay_SetCurrentContext(previous); }
		} scope;
		Clay_SetCurrentContext(context);
		for (const auto identity : headerRoots)
			if (!Clay_GetElementData(Clay_ElementId{.id = identity}).found)
				return {};
		harness.interfaceClayContext = context;
		harness.capturedWindowFrame = tree.frameNumber;
		return {};
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::AgenticScenario));
	}
}
#endif

/* Compile a real pointer click against a unique completed developer-header element. */
[[nodiscard]] Result<agentic::Json>
demo_agentic_interface_click(AppService& application, WindowId window, std::string_view suffix,
							 [[maybe_unused]] DemoAgenticVerificationHarness& harness) noexcept {
	try {
		const auto& ui = ::FlowUi::test::requireValue(devSystems::devUi(application, window)).get();
		const auto& tree = ui.devTreeSnapshot();
		std::uint64_t instance_id = 0;
#if !FLOW_UI_DEV_CAPTURE_CLAY
		std::uint32_t clayId = 0;
#endif
		for (const auto& node : tree.flow.nodes) {
			if (node.definition != FSEL::RadioChoice::definitionId ||
				!tree.string(node.debugName).ends_with(suffix))
				continue;
			if (instance_id)
				return unexpectedError(
					agentic::agentic_error(agentic::AgenticError::invalid_request));
			instance_id = node.instance.value;
#if !FLOW_UI_DEV_CAPTURE_CLAY
			clayId = node.expectedClayId;
#endif
		}
		if (!instance_id)
			return unexpectedError(agentic::agentic_error(agentic::AgenticError::unavailable));
#if FLOW_UI_DEV_CAPTURE_CLAY
		const auto selector =
			agentic::Json::make_object({{"flow_instance_id", agentic::decimal(instance_id)}});
#else
		if (!harness.interfaceClayContext || !clayId ||
			harness.capturedWindowFrame != tree.frameNumber)
			return unexpectedError(agentic::agentic_error(agentic::AgenticError::unavailable));
		struct ContextScope {
			Clay_Context* previous = Clay_GetCurrentContext();
			~ContextScope() noexcept { Clay_SetCurrentContext(previous); }
		} scope;
		Clay_SetCurrentContext(harness.interfaceClayContext);
		const auto element = Clay_GetElementData(Clay_ElementId{.id = clayId});
		const auto& bounds = element.boundingBox;
		const auto dimensions = ui.dev_layout_dimensions();
		const auto left = std::max(0.0, static_cast<double>(bounds.x));
		const auto top = std::max(0.0, static_cast<double>(bounds.y));
		const auto right = std::min(static_cast<double>(dimensions.width),
									static_cast<double>(bounds.x) + bounds.width);
		const auto bottom = std::min(static_cast<double>(dimensions.height),
									 static_cast<double>(bounds.y) + bounds.height);
		if (!element.found || right <= left || bottom <= top)
			return unexpectedError(agentic::agentic_error(agentic::AgenticError::unavailable));
		agentic::AgenticCustomInteractionTarget target;
		target.target_id = "demo.dev_interface." + std::to_string(window) + "." +
						   std::string(suffix.starts_with('/') ? suffix.substr(1) : suffix);
		target.label = std::string(suffix);
		target.bounds = {bounds.x, bounds.y, bounds.width, bounds.height};
		target.clips.emplace_back(
			agentic::AgenticInteractionRegion{left, top, right - left, bottom - top});
		target.window_id = window;
		target.revision = tree.generation;
		target.app_tick = tree.app_tick;
		target.window_frame = tree.frameNumber;
		target.observe = [&application, window, clayId](
							 const auto&) -> Result<agentic::AgenticCustomInteractionObservation> {
			const auto& interaction = ::FlowUi::test::requireValue(devSystems::devUi(application, window))
										  .get()
										  .dev_completed_interaction();
			const auto member = [clayId](const auto& identities) {
				return std::find(identities.begin(), identities.end(), clayId) != identities.end();
			};
			agentic::AgenticCustomInteractionObservation observation;
			observation.hovered = member(interaction.hoveredElementIds);
			observation.pressed = member(interaction.pressedElementIds);
			observation.held = member(interaction.heldElementIds);
			observation.released = member(interaction.releasedElementIds);
			return observation;
		};
		const auto selector =
			agentic::Json::make_object({{"custom_id", target.target_id},
										{"custom_revision", agentic::decimal(target.revision)}});
		auto runtime = ::FlowUi::test::requireValue(devSystems::agentic_workflow(application))
						   .get()
						   .interaction_runtime();
		if (!runtime)
			return unexpectedError(runtime.error());
		const auto registered = (*runtime)->targets().register_target(std::move(target));
		if (!registered)
			return unexpectedError(registered.error());
#endif
		return agentic::Json::make_object(
			{{"mode", "common_controls"},
			 {"window_id", agentic::decimal(window)},
			 {"deadline_ns", "10000000000"},
			 {"limits", agentic::Json::make_object({{"maximum_frames", "64"},
													{"maximum_spans", "64"},
													{"maximum_steps", "8"},
													{"maximum_observations", "128"},
													{"maximum_artifact_bytes", "1048576"}})},
			 {"steps", agentic::Json::make_array({agentic::Json::make_object(
						   {{"operation", "click"},
							{"target", selector},
							{"expect", agentic::Json::make_array(
										   {"target_hovered", "target_pressed", "target_released",
											"layout_completed"})}})})}});
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::AgenticScenario));
	}
}

/* Exercise developer navigation through pointer routing and restore the closed fixture. */
[[nodiscard]] Status
register_demo_agentic_verification_scenario(AppService& application,
											DemoAgenticVerificationHarness& harness) noexcept {
	try {
		agentic::AgenticScenario scenario;
		scenario.descriptor.scenario_id = "demo.dev_interface.catalogue";
		scenario.descriptor.revision = "1";
		scenario.descriptor.fixture_id = "developer-interface-catalogue-v1";
		scenario.descriptor.digest =
			"sha256:" +
			agentic::sha256("demo.dev_interface.catalogue:developer-interface-catalogue-v1:seed17");
		scenario.descriptor.description =
			"Open the closed developer interface, click Catalogue, verify completed catalogue "
			"surfaces, then click Inspect and close the interface.";
		scenario.descriptor.seed = 17u;
		scenario.descriptor.deadline_ns = 30'000'000'000ull;
		scenario.descriptor.mutating = true;
		scenario.descriptor.assertions = agentic::Json::make_array(
			{agentic::Json::make_object({{"id", "catalogue_pointer_routing"}, {"expected", true}}),
			 agentic::Json::make_object(
				 {{"id", "catalogue_completed_layout"}, {"expected", true}})});
		scenario.setup = [&harness](const agentic::AgenticScenarioContext& context) {
			return run_demo_scenario_step([&]() -> Result<agentic::AgenticScenarioProgress> {
				if (!context.application || context.seed != 17u)
					return unexpectedError(
						agentic::agentic_error(agentic::AgenticError::invalid_request));
				auto& application = *context.application;
				if (!harness.opening_requested) {
					harness = DemoAgenticVerificationHarness{};
					harness.interface_window = demo_agentic_interface_window(application);
					if (harness.interface_window != InvalidWindowId)
						harness.opening_frame =
							::FlowUi::test::requireValue(devSystems::devUi(application, harness.interface_window))
								.get()
								.dev_completed_window_frame();
					harness.opening_requested = true;
					devSystems::request_dev_interface_toggle(application);
					return agentic::AgenticScenarioProgress::pending;
				}
				harness.interface_window = demo_agentic_interface_window(application);
				if (harness.interface_window == InvalidWindowId ||
					::FlowUi::test::requireValue(devSystems::devUi(application, harness.interface_window))
							.get()
							.dev_completed_window_frame() <= harness.opening_frame)
					return agentic::AgenticScenarioProgress::pending;
#if !FLOW_UI_DEV_CAPTURE_CLAY
				if (!harness.interfaceClayContext ||
					harness.capturedWindowFrame !=
						::FlowUi::test::requireValue(devSystems::devUi(application, harness.interface_window))
							.get()
							.dev_completed_window_frame())
					return agentic::AgenticScenarioProgress::pending;
#endif
				return agentic::AgenticScenarioProgress::complete;
			});
		};
		scenario.step = [&harness](const agentic::AgenticScenarioContext& context) {
			return run_demo_scenario_step([&]() -> Result<agentic::AgenticScenarioProgress> {
				auto& application = *context.application;
				if (harness.click_job_id.empty()) {
					auto plan = demo_agentic_interface_click(application, harness.interface_window,
															 "/tab-catalogue", harness);
					if (!plan)
						return unexpectedError(plan.error());
					auto started = ::FlowUi::test::requireValue(devSystems::agentic_workflow(application))
									   .get()
									   .start_interaction(*plan);
					if (!started)
						return unexpectedError(started.error());
					harness.click_job_id = *started;
				}
				const auto result = ::FlowUi::test::requireValue(devSystems::agentic_workflow(application))
										.get()
										.query_interaction(harness.click_job_id);
				if (!result)
					return unexpectedError(result.error());
				if (result->phase == agentic::AgenticInteractionPhase::failed ||
					result->phase == agentic::AgenticInteractionPhase::canceled)
					return unexpectedError(
						agentic::agentic_error(agentic::AgenticError::incomplete));
				return result->phase == agentic::AgenticInteractionPhase::completed
						   ? agentic::AgenticScenarioProgress::complete
						   : agentic::AgenticScenarioProgress::pending;
			});
		};
		scenario.verify = [&harness](const agentic::AgenticScenarioContext& context) {
			return run_demo_scenario_step([&]() -> Result<agentic::AgenticScenarioProgress> {
				auto& application = *context.application;
				const auto result = ::FlowUi::test::requireValue(devSystems::agentic_workflow(application))
										.get()
										.query_interaction(harness.click_job_id);
				if (!result)
					return unexpectedError(result.error());
				const auto& tree =
					::FlowUi::test::requireValue(devSystems::devUi(application, harness.interface_window))
						.get()
						.devTreeSnapshot();
				const auto contains_definition = [&](FlowDefinitionID identity) {
					return std::ranges::any_of(tree.flow.nodes, [&](const auto& node) {
						return node.definition == identity;
					});
				};
				const bool complete_layout =
					contains_definition(DefinitionID("flowui.dev_interface.catalogue.selector")) &&
					contains_definition(DefinitionID("flowui.dev_interface.catalogue.workbench"));
				const auto capabilities =
					::FlowUi::test::requireValue(devSystems::agentic_workflow(application))
						.get()
						.capabilities();
				if (!capabilities)
					return unexpectedError(capabilities.error());
				for (const auto& [identity, passed] :
					 {std::pair{"catalogue_pointer_routing",
								result->execution_succeeded &&
									result->assertion_verdict ==
										agentic::AgenticInteractionVerdict::passed},
					  std::pair{"catalogue_completed_layout", complete_layout}}) {
					agentic::AgenticScenarioAction assertion;
					assertion.name = identity;
					assertion.target = "Developer Interface Catalogue";
					assertion.assertion = true;
					assertion.passed = passed;
					assertion.state_revision = tree.generation;
					assertion.observed_frame =
						agentic::EvidenceFrameKey{capabilities->run_id, tree.app_tick,
												  tree.frameNumber, harness.interface_window};
					assertion.arguments =
						agentic::Json::make_object({{"expected", true}, {"observed", passed}});
					requireStatus(context.record_action(assertion));
				}
				return agentic::AgenticScenarioProgress::complete;
			});
		};
		scenario.cleanup = [&harness](const agentic::AgenticScenarioContext& context) {
			return run_demo_scenario_step([&]() -> Result<agentic::AgenticScenarioProgress> {
				if (!harness.opening_requested)
					return agentic::AgenticScenarioProgress::complete;
				auto& application = *context.application;
				if (harness.interface_window == InvalidWindowId) {
					harness = DemoAgenticVerificationHarness{};
					return agentic::AgenticScenarioProgress::complete;
				}
				if (harness.cleanup_job_id.empty()) {
					auto plan = demo_agentic_interface_click(application, harness.interface_window,
															 "/tab-inspect", harness);
					if (!plan)
						return unexpectedError(plan.error());
					auto started = ::FlowUi::test::requireValue(devSystems::agentic_workflow(application))
									   .get()
									   .start_interaction(*plan);
					if (!started)
						return unexpectedError(started.error());
					harness.cleanup_job_id = *started;
				}
				const auto result = ::FlowUi::test::requireValue(devSystems::agentic_workflow(application))
										.get()
										.query_interaction(harness.cleanup_job_id);
				if (!result)
					return unexpectedError(result.error());
				if (result->phase == agentic::AgenticInteractionPhase::failed ||
					result->phase == agentic::AgenticInteractionPhase::canceled)
					return unexpectedError(
						agentic::agentic_error(agentic::AgenticError::incomplete));
				if (result->phase != agentic::AgenticInteractionPhase::completed)
					return agentic::AgenticScenarioProgress::pending;
				if (!harness.closing_requested) {
					devSystems::request_dev_interface_toggle(application);
					harness.closing_requested = true;
					return agentic::AgenticScenarioProgress::pending;
				}
				harness = DemoAgenticVerificationHarness{};
				return agentic::AgenticScenarioProgress::complete;
			});
		};
		return ::FlowUi::test::requireValue(devSystems::agentic_workflow(application))
			.get()
			.register_scenario(std::move(scenario));
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::AgenticScenario));
	}
}

#endif
