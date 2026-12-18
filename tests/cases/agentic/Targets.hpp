#pragma once

[[nodiscard]] bool sameGeometry(const agentic::AgenticResolvedInteractionTarget& previous,
								const agentic::AgenticResolvedInteractionTarget& current) noexcept {
	const auto same_region = [](const auto& first, const auto& second) {
		return first.x == second.x && first.y == second.y && first.width == second.width &&
			   first.height == second.height;
	};
	return previous.clay_id == current.clay_id &&
		   previous.flow_instance_id == current.flow_instance_id &&
		   same_region(previous.bounds, current.bounds) &&
		   same_region(previous.visible_region, current.visible_region) &&
		   previous.z_index == current.z_index && previous.paint_order == current.paint_order &&
		   previous.floating == current.floating;
}

/* Publish after the managed frame releases the sealed storage lease; read genuine completed Clay
 * facts. */
[[nodiscard]] Status publishTargets(AppService& application, EditorState& state,
									float ui_scale) noexcept {
	try {
		auto runtime =
			ValueOrThrow(devSystems::agentic_workflow(application)).get().interaction_runtime();
		if (!runtime)
			return unexpectedError(runtime.error());
		auto& targets = (*runtime)->targets();
		for (auto& alias : state.aliases) {
			agentic::AgenticInteractionTarget selector;
			selector.kind = agentic::AgenticTargetKind::flow_instance;
			selector.window_id = application.mainWindowId();
			const auto& ui = ValueOrThrow(devSystems::devUi(application, selector.window_id)).get();
			const auto& tree = ui.devTreeSnapshot();
#if !FLOWUI_CONFIG_DEV_CAPTURE_CLAY
			std::uint32_t expectedClayId = 0;
#endif
			bool ambiguous = false;
			for (const auto& node : tree.flow.nodes) {
				if (node.definition != alias.definition ||
					FlowUi::devSystems::tooling::hasFlag(
						node.flags, FlowUi::devSystems::tooling::DevFlowNodeFlag::InternalDev))
					continue;
				if (node.instance.value != alias.identity.value)
					continue;
				if (selector.flow_instance_id) {
					ambiguous = true;
					break;
				}
				selector.flow_instance_id = node.instance.value;
#if !FLOWUI_CONFIG_DEV_CAPTURE_CLAY
				expectedClayId = node.expectedClayId;
#endif
			}
			// Optional aliases disappear on absent/ambiguous layouts; never select a first match.
			if (ambiguous)
				selector.flow_instance_id = 0;
#if FLOWUI_CONFIG_DEV_CAPTURE_CLAY
			auto current =
				targets.resolve(application, application.mainWindowId(), selector, ui_scale);
#else
			Result<agentic::AgenticResolvedInteractionTarget> current =
				unexpectedError(agentic::agentic_error(agentic::AgenticError::unavailable));
			if (selector.flow_instance_id && expectedClayId && state.mainClayContext &&
				tree.frameNumber == ui.dev_completed_window_frame() &&
				tree.app_tick == ui.dev_completed_app_tick()) {
				struct ContextScope {
					Clay_Context* previous = Clay_GetCurrentContext();
					~ContextScope() noexcept { Clay_SetCurrentContext(previous); }
				} scope;
				Clay_SetCurrentContext(state.mainClayContext);
				const auto element = Clay_GetElementData(Clay_ElementId{.id = expectedClayId});
				const auto dimensions = ui.dev_layout_dimensions();
				const auto& bounds = element.boundingBox;
				const auto left = std::max(0.0, static_cast<double>(bounds.x));
				const auto top = std::max(0.0, static_cast<double>(bounds.y));
				const auto right = std::min(static_cast<double>(dimensions.width),
											static_cast<double>(bounds.x) + bounds.width);
				const auto bottom = std::min(static_cast<double>(dimensions.height),
											 static_cast<double>(bounds.y) + bounds.height);
				if (element.found && bounds.width > 0 && bounds.height > 0 && right > left &&
					bottom > top) {
					agentic::AgenticResolvedInteractionTarget resolved;
					resolved.selector = selector;
					resolved.bounds = {bounds.x, bounds.y, bounds.width, bounds.height};
					resolved.visible_region = {left, top, right - left, bottom - top};
					resolved.layout_point = {(left + right) / 2, (top + bottom) / 2};
					resolved.window_point = {resolved.layout_point.x * ui_scale,
											 resolved.layout_point.y * ui_scale};
					resolved.clay_id = expectedClayId;
					resolved.flow_instance_id = selector.flow_instance_id;
					resolved.tree_generation = tree.generation;
					resolved.layout_revision = tree.frameNumber;
					resolved.window_frame = tree.frameNumber;
					resolved.app_tick = tree.app_tick;
					resolved.layout_to_window_x = resolved.layout_to_window_y = ui_scale;
					current = std::move(resolved);
				}
			}
#endif
			if (!current || current->visible_region.width != current->bounds.width ||
				current->visible_region.height != current->bounds.height) {
				if (alias.previous) {
					const auto removed = targets.unregister_target(alias.targetId, alias.revision);
					if (!removed)
						return removed;
					alias.previous.reset();
				}
				continue;
			}
			if (alias.previous && sameGeometry(*alias.previous, *current))
				continue;
			if (alias.revision == UINT64_MAX)
				return unexpectedError(
					agentic::agentic_error(agentic::AgenticError::budget_exhausted));
			agentic::AgenticCustomInteractionTarget owned;
			owned.target_id = alias.targetId;
			owned.label = alias.targetId;
			owned.bounds = current->bounds;
			owned.clips.emplace_back(current->visible_region);
			owned.window_id = application.mainWindowId();
			owned.app_tick = current->app_tick;
			owned.window_frame = current->window_frame;
			owned.revision = ++alias.revision;
			owned.paint_order = current->paint_order;
			owned.z_index = current->z_index;
			owned.floating = current->floating;
			const auto clay_id = static_cast<std::uint32_t>(current->clay_id);
			owned.observe = [&application, &state,
							 clay_id](const agentic::AgenticResolvedInteractionTarget&)
				-> Result<agentic::AgenticCustomInteractionObservation> {
				const auto selected = devSystems::devUi(application, application.mainWindowId());
				if (!selected)
					return unexpectedError(selected.error());
				const auto& ui = selected->get();
				const auto& actual = ui.dev_completed_interaction();
				const auto member = [clay_id](const auto& values) {
					return std::find(values.begin(), values.end(), clay_id) != values.end();
				};
				agentic::AgenticCustomInteractionObservation observed;
				observed.hovered = member(actual.hoveredElementIds);
				observed.pressed = member(actual.pressedElementIds);
				observed.held = member(actual.heldElementIds);
				observed.released = member(actual.releasedElementIds);
				observed.outcome = snapshot(state.editor);
				return observed;
			};
			const auto registered = targets.register_target(std::move(owned));
			if (!registered)
				return registered;
			alias.previous = std::move(*current);
		}
		return {};
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(agentic::agentic_error(agentic::AgenticError::invalid_request));
	}
}
