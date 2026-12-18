#include "devSystems/devInterface/Memory/Workbench/DevMemoryHistoryViewport.hpp"
#include "FlowUi/Public/Core/Service/graphics/Color.hpp"
#include "FlowUi/Public/Contracts/input/Key.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#include "FlowUi/Private/Core/UserInterface/text/TextLayoutService.hpp"
#include "FlowUi/Public/Core/Service/managers/ViewPortManager.hpp"
#include "devSystems/devInterface/CommonViewportDrawList.hpp"
#include "devSystems/devInterface/Permanents/Backend/DevTheme.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
namespace FlowUi::devSystems::interface_elements {
namespace {
constexpr float gutter = 68, navigator_height = 18;
[[nodiscard]] bool contains(Clay_BoundingBox bounds, float horizontal, float vertical) noexcept {
	return horizontal >= bounds.x && vertical >= bounds.y && horizontal < bounds.x + bounds.width &&
		   vertical < bounds.y + bounds.height;
}

[[nodiscard]] std::string reading(uint64_t value, bool counts, bool decimal) {
	return counts ? std::to_string(value) : memory_bytes(value, decimal);
}
[[nodiscard]] std::string axis_reading(uint64_t value, bool counts, bool decimal) {
	if (counts && value >= 1'000'000) {
		char compact[32];
		std::snprintf(compact, sizeof(compact), "%.1f%s",
					  double(value) / (value >= 1'000'000'000 ? 1e9 : 1e6),
					  value >= 1'000'000'000 ? "G" : "M");
		return compact;
	}
	auto label = reading(value, counts, decimal);
	const auto point = label.find('.');
	if (point != std::string::npos) {
		auto end = label.find(' ', point);
		if (end != std::string::npos) {
			while (end > point + 1 && label[end - 1] == '0')
				label.erase(--end, 1);
			if (end == point + 1)
				label.erase(point, 1);
		}
	}
	return label;
}
[[nodiscard]] std::string change(uint64_t before, uint64_t after, bool counts, bool decimal) {
	return std::string(after >= before ? "+" : "-") +
		   reading(after >= before ? after - before : before - after, counts, decimal);
}
[[nodiscard]] std::string_view active_label(const MemoryHistoryLane& lane) noexcept {
	return lane.metric											  ? "Sub-Allocations"
		   : lane.key.source == memory_sources::kProcess.id		  ? "Resident"
		   : lane.key.source == memory_sources::kGraphicsHeaps.id ? "Allocations"
																  : "Active";
}
[[nodiscard]] std::string_view backing_label(const MemoryHistoryLane& lane) noexcept {
	return lane.metric											  ? "Pages"
		   : lane.key.source == memory_sources::kProcess.id		  ? "Virtual"
		   : lane.key.source == memory_sources::kGraphicsHeaps.id ? "Blocks"
																  : "Backing";
}
[[nodiscard]] std::string_view operation_label(MemoryOperation operation) noexcept {
	constexpr std::array<std::string_view, 14> names{
		"Allocate",		"Release",	   "Arena reset",	   "Pool merge",	  "Backing grow",
		"Backing trim", "Reserve",	   "Reallocate",	   "Rehash",		  "GPU create",
		"GPU retire",	"GPU destroy", "External acquire", "External release"};
	const auto index = size_t(operation);
	return index < names.size() ? names[index] : "Operation";
}
[[nodiscard]] Clay_Color operation_color(MemoryOperation operation) noexcept {
	switch (operation) {
	case MemoryOperation::BackingGrow:
	case MemoryOperation::ContainerReallocate:
	case MemoryOperation::ContainerRehash:
		return interface_theme::kStatusAmber;
	case MemoryOperation::BackingTrim:
	case MemoryOperation::ArenaReset:
	case MemoryOperation::PoolBlockMerge:
	case MemoryOperation::GpuDestroy:
		return interface_theme::kAccentSeaGlass;
	default:
		return interface_theme::kTextSecondary;
	}
}
struct Rectangle {
	Clay_BoundingBox bounds{};
	Clay_Color color{};
};
struct Label {
	std::string value{};
	Clay_BoundingBox bounds{};
	Clay_Color color{};
	bool right = false;
};
struct MemoryHistoryViewportPayload {
	uint64_t revision = 0;
};
struct MemoryHistoryViewportModel {
	std::vector<MemoryHistoryLane> lanes{};
	std::string message{};
	uint64_t view_begin_ns = 0, view_end_ns = 0, retained_begin_ns = 0, retained_end_ns = 0;
	uint64_t selected_ns = 0, range_begin_ns = 0, range_end_ns = 0;
	uint64_t scope = 0, window = 0, history_settings_key = 0;
	bool decimal = false;

	void capture(const DevMemoryWorkbenchState& state) {
		lanes = state.lanes;
		message = state.message;
		view_begin_ns = state.view_begin_ns;
		view_end_ns = state.view_end_ns;
		retained_begin_ns = state.retained_begin_ns;
		retained_end_ns = state.retained_end_ns;
		selected_ns = state.selected_ns;
		range_begin_ns = state.range_begin_ns;
		range_end_ns = state.range_end_ns;
		scope = state.scope;
		window = state.window;
		history_settings_key = state.history_settings_key;
		decimal = state.decimal;
	}
};

} // namespace
struct DevMemoryHistoryController::Impl {
	std::vector<Rectangle> pending{};
	std::vector<Label> labels{};
	CommonViewportDrawList geometry{};
	std::vector<MemoryHistoryLane> presented_lanes{};
	MemoryHistoryViewportModel candidate{};
	::FlowUi::detail::text::TextLayoutService text{};
	ViewPortManager* viewports = nullptr;
	DevMemoryWorkbenchState* state = nullptr;
	DevMemoryReporting* reporting = nullptr;
	const ::FlowUi::detail::manager_storage::FontFrameView* fonts = nullptr;
	Clay_ElementId image{};
	Clay_BoundingBox bounds{}, presented_bounds{};
	std::string key = "flowui.memory.history";
	CommonViewportHandle<MemoryHistoryViewportPayload> viewport{};
	uint64_t candidateRevision = 0;
	uint64_t presented_begin = 0, presented_end = 0, presented_retained_begin = 0,
			 presented_retained_end = 0;
	uint64_t presented_settings = 0, presented_scope = 0, presented_window = 0;
	uint64_t press_ns = 0, press_begin = 0, press_end = 0, hover_ns = 0, last_click_ns = 0,
			 navigator_offset_ns = 0;
	float font_scale = 1, press_x = 0, last_click_x = 0;
	size_t hover_lane = 0;
	int drag_button = -1;
	bool navigator_drag = false;
	bool seen = false, presentedSeen = false, created = false, recorded = false, replay_failed = false,
		 dragged = false, keyboard_focus = false, geometryReady = false;
	void pause() {
		if (state && reporting) {
			hold_memory_history(*state, *reporting);
			state->following = false;
		}
	}
	[[nodiscard]] Status record(ViewportContext& context, const MemoryHistoryViewportPayload& payload) {
		recorded = false;
		const auto extent = context.surfaceExtent();
		if (!seen || payload.revision != candidateRevision || !fonts || !extent.drawable())
			return unexpectedError(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		if (!geometryReady)
			return {};
		const auto* face = ::FlowUi::detail::text::resolveFontFace(fonts, 0);
		if (!face)
			return unexpectedError(
				makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
		geometry.clear();
		geometry.reserve(pending.size() + labels.size() * 3, labels.size() * 24);
		const float scale_x = extent.width / bounds.width, scale_y = extent.height / bounds.height;
		for (const auto& rectangle : pending) {
			const float left = std::round(rectangle.bounds.x * scale_x),
						top = std::round(rectangle.bounds.y * scale_y);
			geometry.rectangle(
				{left, top,
				 std::max(1.0f,
						  std::round((rectangle.bounds.x + rectangle.bounds.width) * scale_x) -
							  left),
				 std::max(1.0f,
						  std::round((rectangle.bounds.y + rectangle.bounds.height) * scale_y) -
							  top)},
				rectangle.color);
		}
		for (const auto& label : labels) {
			const auto& layout = text.layout({.text = label.value,
											  .fontView = fonts,
											  .pointsToPixelsScale = font_scale,
											  .fontSize = 10,
											  .includeGlyphGeometry = true});
			if (!layout.success)
				return unexpectedError(
					makeError(ErrorCode::ViewportRecordingFailed, ErrorSite::ViewportRecord));
			float text_width = 0;
			for (const auto& glyph : layout.glyphs)
				text_width = std::max(text_width, glyph.x + glyph.width);
			const float offset =
				label.right ? std::max(0.0f, label.bounds.width - text_width - 4) : 2;
			const float top =
				label.bounds.y + std::max(0.0f, (label.bounds.height - layout.lineHeight) / 2);
			geometry.pushClip({label.bounds.x * scale_x, label.bounds.y * scale_y,
							   label.bounds.width * scale_x, label.bounds.height * scale_y});
			const size_t first = geometry.glyphCount();
			for (const auto& glyph : layout.glyphs)
				geometry.glyph(
					{face->metricsRevision, face->faceGeneration, glyph.glyphIndex, face->id},
					{(label.bounds.x + offset + glyph.x) * scale_x, (top + glyph.y) * scale_y,
					 glyph.width * scale_x, glyph.height * scale_y});
			geometry.glyphRun(first, label.color);
			geometry.popClip();
		}
		auto drawn = geometry.draw(context);
		replay_failed = !drawn;
		if (!drawn)
			return drawn;
		recorded = true;
		return {};
	}
};
DevMemoryHistoryController::DevMemoryHistoryController() : impl_(std::make_unique<Impl>()) {}
DevMemoryHistoryController::~DevMemoryHistoryController() = default;
void DevMemoryHistoryController::begin_frame(ViewPortManager& viewports) {
	auto& controller = *impl_;
	controller.viewports = &viewports;
	if (!controller.presentedSeen) {
		if (controller.state) {
			controller.state->following = controller.state->analysis.dataset == 0;
			controller.state->held_data.reset();
			controller.state->held_events.clear();
			controller.state->selected_ns = controller.state->hovered_ns = 0;
			controller.state->range_begin_ns = controller.state->range_end_ns = 0;
			controller.state->history_settings_open = controller.state->history_window_open = false;
			controller.state->next_live_ns = controller.state->next_history_ns = 0;
		}
		controller.state = nullptr;
		controller.reporting = nullptr;
		controller.presented_bounds = {};
		controller.drag_button = -1;
	}
	controller.seen = false;
	controller.recorded = false;
	controller.geometryReady = false;
	controller.fonts = nullptr;
}
void DevMemoryHistoryController::draw(UiManager& manager, Clay_ElementId image,
									  DevMemoryWorkbenchState& state,
									  DevMemoryReporting& reporting) {
	auto& controller = *impl_;
	controller.state = &state;
	controller.reporting = &reporting;
	controller.seen = true;
	controller.image = image;
	state.externally_paused = reporting.status().freeze_owner_count > 0;
	const auto& input = manager.getCurrentFrameInput();
	const auto& previous = manager.getPreviousFrameInput();
	const auto bounds = controller.presented_bounds;
	const bool valid = controller.presented_scope == state.scope &&
					   controller.presented_window == state.window &&
					   controller.presented_settings == state.history_settings_key &&
					   controller.presented_end > controller.presented_begin &&
					   controller.presented_retained_end > controller.presented_retained_begin &&
					   bounds.width > gutter && bounds.height > navigator_height;
	const bool covered = state.history_settings_open || state.history_window_open;
	if (!valid || covered || !input.windowFocused)
		controller.drag_button = -1;
	const bool hovered = valid && !covered && contains(bounds, input.mouseX, input.mouseY);
	const float plot_width = std::max(1.0f, bounds.width - gutter - 8);
	const bool navigator = hovered && input.mouseX >= bounds.x + gutter &&
						   input.mouseX <= bounds.x + gutter + plot_width &&
						   input.mouseY >= bounds.y + bounds.height - navigator_height;
	const bool plot = hovered && input.mouseY < bounds.y + bounds.height - navigator_height &&
					  input.mouseX >= bounds.x + gutter;
	const auto fraction = [&](float horizontal) {
		return std::clamp(double(horizontal - bounds.x - gutter) / plot_width, 0.0, 1.0);
	};
	const auto time_at = [&](float horizontal) {
		return controller.presented_begin +
			   uint64_t(fraction(horizontal) *
						(controller.presented_end - controller.presented_begin));
	};
	controller.hover_ns = plot ? time_at(input.mouseX) : 0;
	state.hovered_ns = controller.hover_ns;
	if (plot && !controller.presented_lanes.empty())
		controller.hover_lane = std::min(controller.presented_lanes.size() - 1,
										 size_t(std::max(0.0f, input.mouseY - bounds.y) /
												std::max(1.0f, bounds.height - navigator_height) *
												controller.presented_lanes.size()));
	if ((plot || navigator) && controller.drag_button < 0) {
		for (int button = 0; button < (navigator ? 1 : 3); ++button)
			if (input.mouseDown[size_t(button)] && !previous.mouseDown[size_t(button)]) {
				controller.pause();
				controller.drag_button = button;
				controller.dragged = false;
				controller.keyboard_focus = true;
				controller.press_x = input.mouseX;
				controller.press_ns = time_at(input.mouseX);
				controller.press_begin = state.view_begin_ns;
				controller.press_end = state.view_end_ns;
				controller.navigator_drag = false;
				if (navigator) {
					const auto retained = std::max<uint64_t>(
						1, controller.presented_retained_end - controller.presented_retained_begin);
					const float left = bounds.x + gutter +
									   float(double(controller.presented_begin -
													controller.presented_retained_begin) /
											 retained) *
										   plot_width;
					const float right = bounds.x + gutter +
										float(double(controller.presented_end -
													 controller.presented_retained_begin) /
											  retained) *
											plot_width;
					controller.navigator_drag = true;
					const auto timestamp = controller.presented_retained_begin +
										   uint64_t(fraction(input.mouseX) * retained);
					// Preserve the grab position inside the curtain; outside clicks center it.
					controller.navigator_offset_ns =
						input.mouseX >= left && input.mouseX <= right
							? timestamp - controller.presented_begin
							: (controller.press_end - controller.press_begin) / 2;
				}
				break;
			}
	}
	const auto move_view = [&](long double begin, uint64_t width) {
		width = std::min(width, state.retained_end_ns - state.retained_begin_ns);
		state.view_begin_ns =
			uint64_t(std::clamp(begin, static_cast<long double>(state.retained_begin_ns),
								static_cast<long double>(state.retained_end_ns - width)));
		state.view_end_ns = state.view_begin_ns + width;
		state.duration_ns = width;
		state.next_history_ns = 0;
	};
	if (controller.drag_button >= 0 && valid && input.mouseDown[size_t(controller.drag_button)]) {
		const auto delta = input.mouseX - controller.press_x;
		controller.dragged |= std::abs(delta) >= 3;
		if (controller.navigator_drag) {
			const auto timestamp =
				controller.presented_retained_begin +
				uint64_t(fraction(input.mouseX) *
						 (controller.presented_retained_end - controller.presented_retained_begin));
			const auto width = controller.press_end - controller.press_begin;
			move_view(static_cast<long double>(timestamp) - controller.navigator_offset_ns, width);
		} else if (controller.dragged && controller.drag_button == 0) {
			const auto current = time_at(input.mouseX);
			state.selected_ns = 0;
			state.range_begin_ns = std::min(controller.press_ns, current);
			state.range_end_ns = std::max(controller.press_ns, current);
			state.next_history_ns = 0;
			state.analysis.last_refresh_ns = 0;
		} else if (controller.dragged)
			move_view(static_cast<long double>(controller.press_begin) -
						  double(delta) / plot_width *
							  (controller.press_end - controller.press_begin),
					  controller.press_end - controller.press_begin);
	}
	if (controller.drag_button >= 0 && !input.mouseDown[size_t(controller.drag_button)]) {
		if (plot && controller.drag_button == 0 && !controller.dragged &&
			!controller.navigator_drag) {
			const auto now = memory_now_ns();
			if (now - controller.last_click_ns < 350'000'000ull &&
				std::abs(input.mouseX - controller.last_click_x) < 3)
				state.selected_ns = state.range_begin_ns = state.range_end_ns = 0;
			else {
				state.selected_ns = time_at(input.mouseX);
				state.range_begin_ns = state.range_end_ns = 0;
			}
			controller.last_click_ns = now;
			controller.last_click_x = input.mouseX;
			state.next_live_ns = state.next_history_ns = 0;
		}
		controller.drag_button = -1;
	}
	if (plot && input.scrollY) {
		controller.pause();
		if (input.shift)
			move_view(static_cast<long double>(state.view_begin_ns) +
						  input.scrollY * .1 * (state.view_end_ns - state.view_begin_ns),
					  state.view_end_ns - state.view_begin_ns);
		else
			zoom_memory_view(state, std::pow(1.08, -input.scrollY), fraction(input.mouseX));
	}
	if (controller.keyboard_focus && valid && !covered && input.windowFocused &&
		!manager.inputFields().hasPrimaryFieldFocus()) {
		const auto pressed = [&](int key) {
			return input.keyDown[size_t(key)] && !previous.keyDown[size_t(key)];
		};
		if (pressed(FlowUi::keyCode(FlowUi::Key::Left)) ||
			pressed(FlowUi::keyCode(FlowUi::Key::Right))) {
			controller.pause();
			pan_memory_view(state, pressed(FlowUi::keyCode(FlowUi::Key::Left)) ? -1 : 1);
		}
		if (pressed(FlowUi::keyCode(FlowUi::Key::Equal)) ||
			pressed(FlowUi::keyCode(FlowUi::Key::Minus))) {
			controller.pause();
			zoom_memory_view(state, pressed(FlowUi::keyCode(FlowUi::Key::Equal)) ? .5 : 2);
		}
		if (pressed(FlowUi::keyCode(FlowUi::Key::Home))) {
			controller.pause();
			state.fit_pending = true;
			state.next_history_ns = 0;
		}
		if (pressed(FlowUi::keyCode(FlowUi::Key::Escape))) {
			state.selected_ns = state.range_begin_ns = state.range_end_ns = 0;
			state.next_live_ns = state.next_history_ns = 0;
		}
	}
	// A gesture changes the time transform immediately. Reproject held evidence before
	// publishing that transform, so submitted geometry and hit testing describe one scene.
	if (!state.next_history_ns) {
		build_memory_history(state, reporting, size_t(plot_width));
		state.next_history_ns = memory_now_ns() + 100'000'000ull;
	}
	state.inspected_lane = controller.hover_lane;
	state.tooltip.clear();
	if (!state.lanes.empty()) {
		const auto& lane = state.lanes[std::min(controller.hover_lane, state.lanes.size() - 1)];
		const auto& range = lane.range;
		const auto field_reading = [&](uint64_t value, uint16_t fields, MemoryValueField field) {
			return fields & uint16_t(field) ? reading(value, lane.metric, state.decimal)
											: "unavailable";
		};
		if (state.range_end_ns > state.range_begin_ns) {
			char duration[48];
			std::snprintf(duration, sizeof(duration), "Range %.3f s",
						  double(range.duration_ns) / 1e9);
			state.tooltip = duration;
			const auto metric_summary = [&](std::string_view label, uint64_t before, uint64_t after,
											MemoryValueField field) {
				state.tooltip += " · " + std::string(label) + ": " +
								 field_reading(before, range.before_fields, field) + " -> " +
								 field_reading(after, range.after_fields, field);
				if ((range.before_fields & range.after_fields) & uint16_t(field))
					state.tooltip += " (" + change(before, after, lane.metric, state.decimal) + ")";
			};
			metric_summary(active_label(lane), range.active_before, range.active_after,
						   MemoryValueField::LogicalLive);
			metric_summary(backing_label(lane), range.backing_before, range.backing_after,
						   MemoryValueField::Backing);
			if (range.incomplete)
				state.tooltip += " · incomplete coverage";
		} else {
			const auto timestamp = controller.hover_ns ? controller.hover_ns : state.selected_ns;
			if (timestamp >= state.view_begin_ns && timestamp < state.view_end_ns &&
				!lane.columns.empty()) {
				const auto index = std::min(
					lane.columns.size() - 1,
					size_t(static_cast<long double>(timestamp - state.view_begin_ns) *
						   lane.columns.size() / (state.view_end_ns - state.view_begin_ns)));
				const auto& value = lane.columns[index];
				state.tooltip =
					"t = " + memory_history_time_label(timestamp, state.retained_end_ns, 3);
				if (lane.point_ns == timestamp && lane.point_available) {
					const auto& point = lane.point;
					const auto active_field =
						lane.metric ? MemoryValueField::Objects : MemoryValueField::LogicalLive;
					const auto backing_field =
						lane.metric ? MemoryValueField::Capacity : MemoryValueField::Backing;
					const auto active = lane.metric ? point.objectCount : point.logicalLiveBytes;
					const auto backing =
						lane.metric ? point.capacityCount : point.backingAllocatedBytes;
					state.tooltip += " · " + std::string(active_label(lane)) + ": " +
									 field_reading(active, point.value_fields, active_field);
					state.tooltip += " · " + std::string(backing_label(lane)) + ": " +
									 field_reading(backing, point.value_fields, backing_field);
					if (!lane.metric && (point.value_fields & uint16_t(MemoryValueField::Reusable)))
						state.tooltip +=
							" · Reusable " + memory_bytes(point.reusableBytes, state.decimal);
					if (uint16_t(point.flags) & uint16_t(MemorySampleFlag::Incomplete))
						state.tooltip += " · incomplete observation";
				} else if (!value.available || value.mixed_epochs || value.gap)
					state.tooltip += " · No continuous retained observation";
				else
					state.tooltip += " · Bucket " + std::string(active_label(lane)) + " " +
									 field_reading(value.active_min, value.value_fields,
												   MemoryValueField::LogicalLive) +
									 "–" +
									 field_reading(value.active_max, value.value_fields,
												   MemoryValueField::LogicalLive) +
									 " · " + std::string(backing_label(lane)) + " " +
									 field_reading(value.backing_min, value.value_fields,
												   MemoryValueField::Backing) +
									 "–" +
									 field_reading(value.backing_max, value.value_fields,
												   MemoryValueField::Backing);

				if (plot)
					for (const auto& event : lane.events) {
						const auto distance =
							std::abs(static_cast<long double>(event.timestampNs) - timestamp) /
							std::max<uint64_t>(1, state.view_end_ns - state.view_begin_ns) *
							plot_width;
						if (distance <= 4) {
							state.tooltip +=
								" · " + std::string(operation_label(event.operation)) + " " +
								change(event.bytesBefore, event.bytesAfter, false, state.decimal) +
								" · tick " + std::to_string(event.appTick);
							break;
						}
					}
			}
		}
	}
	if (!controller.created) {
		auto render = [candidate = impl_.get()](ViewportContext& context,
												const MemoryHistoryViewportPayload& payload) noexcept
			-> Result<std::span<const ViewportPrimitive>> {
			try {
				const auto rendered = candidate->record(context, payload);
				candidate->replay_failed = !rendered;
				if (!rendered)
					return unexpectedError(rendered.error());
				return context.buffer().finish();
			} catch (...) {
				candidate->replay_failed = true;
				candidate->recorded = false;
				return unexpectedError(makeError(ErrorCode::ViewportRecordingFailed,
												 ErrorSite::ViewportRecord));
			}
		};
		const auto result = controller.viewports->registerCommon(
			CommonViewportDefinition<MemoryHistoryViewportPayload, decltype(render)>{
				.settings = {.clearColor = {0, 0, 0, 1},
							 // Three 2048-column lanes, retained events, overview and labels.
							 .preparationLimits = {.maximumPrimitives = 131072}},
				.key = FlowUi::ResourceKey::fromName(controller.key),
				.render = std::move(render)});
		controller.created = result.has_value();
		if (controller.created)
			controller.viewport = *result;
	}
	if (!controller.created) {
		state.viewport_error = "History viewport creation failed";
		return;
	}
	state.viewport_error = controller.replay_failed ? "History replay failed; retrying" : "";
	controller.candidate.capture(state);
	++controller.candidateRevision;
	Clay_ElementDeclaration declaration{};
	declaration.layout.sizing = {.width = CLAY_SIZING_GROW(0), .height = CLAY_SIZING_GROW(0)};
	declaration.image.imageData = FlowUi::ValueOrThrow(manager.imageData(
		controller.viewport, MemoryHistoryViewportPayload{controller.candidateRevision}, image,
		ViewportPresentation{.fit = TextureFitMode::Contain, .capturePointerOnPress = false}));
	CLAY(image, declaration) {}
}
void DevMemoryHistoryController::prepare(
	const ::FlowUi::detail::manager_storage::FontFrameView& fonts, float font_scale) {
	auto& controller = *impl_;
	controller.fonts = &fonts;
	controller.font_scale = font_scale;
	if (!controller.seen)
		return;
	controller.bounds = Clay_GetElementData(controller.image).boundingBox;
	const auto bounds = controller.bounds;
	controller.pending.clear();
	controller.labels.clear();
	if (bounds.width <= gutter + 8 || bounds.height <= navigator_height)
		return;
	const auto& state = controller.candidate;
	controller.pending.reserve(state.lanes.size() * 4096 + 128);
	controller.labels.reserve(state.lanes.size() * 10 + 8);
	const auto rectangle = [&](float left, float top, float width, float height, Clay_Color color) {
		if (width > 0 && height > 0)
			controller.pending.emplace_back(Rectangle{{left, top, width, height}, color});
	};
	const auto label = [&](std::string value, float left, float top, float width, float height,
						   Clay_Color color, bool right = false) {
		controller.labels.emplace_back(
			Label{std::move(value), {left, top, width, height}, color, right});
	};
	rectangle(0, 0, bounds.width, bounds.height, interface_theme::kDepth0Keel);
	const float plot_width = bounds.width - gutter - 8;
	const float lane_height =
		(bounds.height - navigator_height) / std::max<size_t>(1, state.lanes.size());
	const uint64_t duration = std::max<uint64_t>(1, state.view_end_ns - state.view_begin_ns);
	const auto time_x = [&](uint64_t timestamp) {
		return gutter + float(std::clamp(
							(static_cast<long double>(timestamp) - state.view_begin_ns) / duration,
							0.0L, 1.0L)) *
							plot_width;
	};
	for (size_t lane_index = 0; lane_index < state.lanes.size(); ++lane_index) {
		const auto& lane = state.lanes[lane_index];
		const float top = lane_index * lane_height, graph_top = top + 25,
					bottom = top + lane_height - 26;
		const float height = std::max(1.0f, bottom - graph_top);
		const auto value_y = [&](uint64_t value) {
			return bottom -
				   float(std::clamp(double(value) / std::max<uint64_t>(1, lane.scale), 0.0, 1.0)) *
					   height;
		};
		const auto active_color = lane.metric ? Flow_Color("#3E6094") : Flow_Color("#49B9FF");
		const auto backing_color = lane.metric ? Flow_Color("#10B981") : Flow_Color("#BA8CFF");
		label(lane.label, gutter + 2, top + 2, std::max(1.0f, plot_width - 225), 18,
			  interface_theme::kTextSecondary);
		rectangle(bounds.width - 222, top + 10, 8, 2, active_color);
		label(std::string(active_label(lane)), bounds.width - 211, top + 2, 125, 18, active_color);
		rectangle(bounds.width - 83, top + 10, 8, 2, backing_color);
		label(std::string(backing_label(lane)), bounds.width - 72, top + 2, 66, 18, backing_color);
		for (int tick = 0; tick < 5; ++tick) {
			const float vertical = graph_top + height * tick / 4;
			rectangle(gutter, vertical, plot_width, 1, interface_theme::kBorderPrimary);
			label(axis_reading(uint64_t(static_cast<long double>(lane.scale) * (4 - tick) / 4),
							   lane.metric, state.decimal),
				  0, vertical - 7, gutter - 6, 14, interface_theme::kTextMuted, true);
		}
		// Choose a 1/2/5 decade cadence; all labels share the retained endpoint as zero.
		const double seconds = double(duration) / 1e9;
		const double rough = seconds / std::max(2.0f, plot_width / 110);
		const double decade = std::pow(10.0, std::floor(std::log10(std::max(1e-9, rough))));
		const double normalized = rough / decade;
		const double cadence = (normalized <= 1	  ? 1
								: normalized <= 2 ? 2
								: normalized <= 5 ? 5
												  : 10) *
							   decade;
		const auto time_label = [&](uint64_t timestamp, float horizontal, bool right = false) {
			label(memory_history_time_label(timestamp, state.retained_end_ns,
											cadence < 1 ? (cadence < .01 ? 3 : 2) : 1),
				  horizontal, bottom + 9, 80, 16, interface_theme::kTextMuted, right);
		};
		time_label(state.view_begin_ns, gutter);
		time_label(state.view_end_ns, gutter + plot_width - 80, true);
		for (double offset = cadence; offset < seconds; offset += cadence) {
			const float horizontal = gutter + plot_width * float(1 - offset / seconds);
			rectangle(horizontal, graph_top, 1, height, interface_theme::kBorderPrimary);
			if (horizontal > gutter + 100 && horizontal < gutter + plot_width - 100)
				time_label(state.view_end_ns - uint64_t(offset * 1e9), horizontal - 25);
		}
		rectangle(gutter, graph_top, 1, height, interface_theme::kBorderVisible);
		if (state.range_end_ns > state.range_begin_ns &&
			state.range_end_ns >= state.view_begin_ns &&
			state.range_begin_ns <= state.view_end_ns) {
			const auto left = time_x(state.range_begin_ns), right = time_x(state.range_end_ns);
			auto fill = interface_theme::kAccentSeaGlass;
			fill.a = 32;
			rectangle(left, graph_top, right - left, height, fill);
			for (const auto timestamp : {state.range_begin_ns, state.range_end_ns})
				if (timestamp >= state.view_begin_ns && timestamp <= state.view_end_ns)
					rectangle(time_x(timestamp), graph_top, 1.5f, height,
							  interface_theme::kAccentSeaGlass);
		}
		const auto series = [&](bool backing, Clay_Color color) {
			const uint16_t field =
				uint16_t(backing ? MemoryValueField::Backing : MemoryValueField::LogicalLive);
			const MemoryHistoryColumn* previous = nullptr;
			for (size_t column_index = 0; column_index < lane.columns.size(); ++column_index) {
				const auto& value = lane.columns[column_index];
				if (!value.available || value.mixed_epochs || value.gap ||
					!(value.value_fields & field)) {
					previous = nullptr;
					continue;
				}
				const float left =
								std::max(time_x(value.first_ns),
										 gutter + plot_width * column_index / lane.columns.size()),
							right = std::min(time_x(value.last_ns),
											 gutter + plot_width * (column_index + 1) /
														  lane.columns.size());
				const auto first = backing ? value.backing_first : value.active_first,
						   last = backing ? value.backing_last : value.active_last;
				const float high = value_y(backing ? value.backing_max : value.active_max),
							low = value_y(backing ? value.backing_min : value.active_min);
				auto fill = color;
				fill.a = backing ? 18 : 28;
				rectangle(left, value_y(last), std::max(1.0f, right - left), bottom - value_y(last),
						  fill);
				rectangle(left, value_y(last), std::max(1.0f, right - left), 2, color);
				rectangle(left, high, 1, std::max(2.0f, low - high), color);
				if (previous && previous->epoch == value.epoch &&
					previous->last_ns >= value.first_ns) {
					const float previous_y = value_y(backing ? previous->backing_last
															 : previous->active_last),
								current_y = value_y(first);
					rectangle(left, std::min(previous_y, current_y), 2,
							  std::max(2.0f, std::abs(previous_y - current_y)), color);
				}
				previous = &value;
			}
		};
		const bool reported = std::ranges::any_of(
			lane.columns, [](const auto& value) { return value.available && value.value_fields; });
		if (!reported)
			label(lane.metric ? "Sub-Allocations / Pages not reported by this source"
							  : "No retained byte observations",
				  gutter + 8, graph_top + height / 2 - 8, plot_width - 16, 18,
				  interface_theme::kTextSecondary);
		series(true, backing_color);
		series(false, active_color);
		for (const auto& event : lane.events)
			rectangle(time_x(event.timestampNs), bottom + 2, 2, 6,
					  operation_color(event.operation));
		if (controller.hover_ns >= state.view_begin_ns && controller.hover_ns < state.view_end_ns)
			rectangle(time_x(controller.hover_ns), graph_top, 1, height,
					  interface_theme::kBorderVisible);
		if (state.selected_ns >= state.view_begin_ns && state.selected_ns < state.view_end_ns &&
			state.selected_ns)
			rectangle(time_x(state.selected_ns), graph_top, 1, height,
					  interface_theme::kAccentSignalCoral);
	}
	if (state.lanes.empty())
		label(state.message, gutter, 40, plot_width, 22, interface_theme::kTextMuted);
	const float nav_top = bounds.height - navigator_height;
	rectangle(0, nav_top, bounds.width, 1, interface_theme::kBorderVisible);
	label("Retained", 2, nav_top, gutter - 4, navigator_height, interface_theme::kTextMuted);
	if (state.retained_end_ns > state.retained_begin_ns) {
		for (const auto& lane : state.lanes) {
			uint64_t maximum = 1;
			for (const auto& value : lane.overview)
				maximum = std::max({maximum, value.active_max, value.backing_max});
			const float column_width = plot_width / std::max<size_t>(1, lane.overview.size());
			const auto overview_series = [&](bool backing, Clay_Color color) {
				color.a = 180;
				const MemoryHistoryColumn* previous = nullptr;
				const auto value_y = [&](uint64_t value) {
					return nav_top + 15 - float(double(value) / maximum) * 11;
				};
				for (size_t column = 0; column < lane.overview.size(); ++column) {
					const auto& value = lane.overview[column];
					const auto field =
						backing ? MemoryValueField::Backing : MemoryValueField::LogicalLive;
					if (!value.available || value.mixed_epochs || value.gap ||
						!(value.value_fields & uint16_t(field))) {
						previous = nullptr;
						continue;
					}
					const float left = gutter + column * column_width;
					const float high = value_y(backing ? value.backing_max : value.active_max);
					const float low = value_y(backing ? value.backing_min : value.active_min);
					const float last = value_y(backing ? value.backing_last : value.active_last);
					rectangle(left, last, column_width, 1, color);
					rectangle(left, high, 1, std::max(1.0f, low - high), color);
					if (previous && previous->epoch == value.epoch &&
						previous->last_ns >= value.first_ns) {
						const float previous_y =
							value_y(backing ? previous->backing_last : previous->active_last);
						const float first_y =
							value_y(backing ? value.backing_first : value.active_first);
						rectangle(left, std::min(previous_y, first_y), 1,
								  std::max(1.0f, std::abs(previous_y - first_y)), color);
					}
					previous = &value;
				}
			};
			overview_series(true, lane.metric ? Flow_Color("#10B981") : Flow_Color("#BA8CFF"));
			overview_series(false, lane.metric ? Flow_Color("#3E6094") : Flow_Color("#49B9FF"));
		}
		const auto nav_x = [&](uint64_t timestamp) {
			return gutter + float(double(timestamp - state.retained_begin_ns) /
								  (state.retained_end_ns - state.retained_begin_ns)) *
								plot_width;
		};
		const float left = nav_x(state.view_begin_ns), right = nav_x(state.view_end_ns);
		auto dim = interface_theme::kDepth0Keel;
		dim.a = 150;
		rectangle(gutter, nav_top + 1, left - gutter, 17, dim);
		rectangle(right, nav_top + 1, gutter + plot_width - right, 17, dim);
		auto curtain = interface_theme::kBorderVisible;
		curtain.a = 64;
		rectangle(left, nav_top + 1, right - left, 17, curtain);
		rectangle(left, nav_top + 1, 1, 17, interface_theme::kAccentSeaGlass);
		rectangle(right, nav_top + 1, 1, 17, interface_theme::kAccentSeaGlass);
	}
	controller.geometryReady = true;
}
void DevMemoryHistoryController::submitted() {
	auto& controller = *impl_;
	controller.presentedSeen = controller.seen;
	if (!controller.recorded) {
		controller.presented_bounds = {};
		return;
	}
	controller.presented_bounds = controller.bounds;
	controller.presented_lanes.swap(controller.candidate.lanes);
	controller.presented_scope = controller.candidate.scope;
	controller.presented_window = controller.candidate.window;
	controller.presented_settings = controller.candidate.history_settings_key;
	controller.presented_begin = controller.candidate.view_begin_ns;
	controller.presented_end = controller.candidate.view_end_ns;
	controller.presented_retained_begin = controller.candidate.retained_begin_ns;
	controller.presented_retained_end = controller.candidate.retained_end_ns;
}
void DevMemoryHistoryController::destroy_drained() {
	if (impl_->created && impl_->viewports)
		FlowUi::ValueOrThrow(impl_->viewports->remove(impl_->viewport));
	impl_->geometry.clear();
	impl_->state = nullptr;
	impl_->reporting = nullptr;
	impl_->created = false;
}
uint64_t DevMemoryHistoryController::capacity_bytes() const noexcept {
	uint64_t result = impl_->pending.capacity() * sizeof(Rectangle) +
					  impl_->labels.capacity() * sizeof(Label) + impl_->geometry.capacityBytes() +
					  impl_->text.cache_backing_bytes();
	const auto lanes_capacity = [](const auto& lanes) {
		uint64_t bytes = lanes.capacity() * sizeof(MemoryHistoryLane);
		for (const auto& lane : lanes)
			bytes +=
				(lane.columns.capacity() + lane.overview.capacity()) * sizeof(MemoryHistoryColumn) +
				lane.events.capacity() * sizeof(MemoryOperationRecord) + lane.label.capacity();
		return bytes;
	};
	result += lanes_capacity(impl_->presented_lanes) + lanes_capacity(impl_->candidate.lanes) +
			  impl_->candidate.message.capacity();
	if (impl_->state) {
		result += lanes_capacity(impl_->state->lanes) + lanes_capacity(impl_->state->all_lanes) +
				  impl_->state->tracks.capacity() * sizeof(MemoryWorkbenchTrack);
		for (const auto& sources : impl_->state->lane_sources)
			result += lanes_capacity(sources);
		for (const auto& track : impl_->state->tracks)
			result += track.keys.capacity() * sizeof(MemorySourceKey) +
					  track.history_sources.capacity() * sizeof(MemorySourceId) +
					  track.title.capacity() + track.note.capacity();
	}
	return result;
}
bool DevMemoryHistoryController::owns_scroll(const FrameInput& input) const noexcept {
	return impl_->presentedSeen &&
		   (!impl_->state ||
			!impl_->state->history_settings_open && !impl_->state->history_window_open) &&
		   contains(impl_->presented_bounds, input.mouseX, input.mouseY);
}
} // namespace FlowUi::devSystems::interface_elements
#endif
