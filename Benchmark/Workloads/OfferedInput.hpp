#pragma once
#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "Profiles/Operation.hpp"
#include "Protocols/Schedules.hpp"

#include <chrono>
#include <fstream>
#include <iostream>

namespace bench {
namespace input {
using namespace FlowUi;
using Access = FlowUi::detail::RuntimeTestAccess;
constexpr InputDeviceId device = 0x464c4f57;
[[nodiscard]] inline std::uint64_t clockNs() noexcept {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(
			   std::chrono::steady_clock::now().time_since_epoch())
		.count();
}
[[nodiscard]] inline Clay_ElementDeclaration box(float width, float height,
												 Clay_Color color = {}) noexcept {
	Clay_ElementDeclaration value{};
	value.layout.sizing = {CLAY_SIZING_FIXED(width), CLAY_SIZING_FIXED(height)};
	value.backgroundColor = color;
	return value;
}

struct Demand {
	std::uint64_t due{}, delivered{}, model{}, response{}, frame{};
	unsigned state{};
	int delta{};
};

struct Display {
	std::uint64_t at{}, frame{};
	unsigned consumed{}, state{};
};

/** One sequential sample. A whole batch shares a draw but only its final model is visible. */
struct Trial {
	std::vector<Demand> actions;
	std::vector<Display> frames;
	OfferedRate schedule;
	std::uint64_t origin{}, duration{}, peakBacklogAge{};
	unsigned rate{}, sent{}, consumed{}, drawn{}, state{}, externalMoves{};
	bool wheel{};

	Trial(unsigned hz, unsigned count, bool scrolling)
		: schedule(*OfferedRate::create(hz, count, 256)),
		  duration((count * secondNs + hz - 1) / hz), rate(hz), state(scrolling ? 0u : 999u),
		  wheel(scrolling) {
		frames.reserve((duration / secondNs + 6) * 8192);
		actions.reserve(count);
		for (unsigned index = 0; index < count; ++index) {
			const auto position = wheel ? std::min(index + 1, count - index - 1) : index % 1000;
			actions.emplace_back(Demand{.due = schedule.deadline(index),
										.state = position,
										.delta = index < count / 2 ? -1 : 1});
		}
	}

	[[nodiscard]] bool offer(InputSink& sink, WindowId window, std::uint64_t now) noexcept {
		const auto elapsed = now - origin;
		peakBacklogAge = std::max(peakBacklogAge, schedule.backlogAge(elapsed));
		schedule.pump(elapsed, [&](std::uint32_t index, std::uint64_t due, std::uint64_t planned) {
			auto& action = actions[index];
			if (index != sent || action.due != due || planned < due)
				return false;
			action.delivered = clockNs() - origin;
			++sent;
			if (wheel)
				return bool(
					sink.scroll({.device = device, .target = window, .y = float(action.delta)}));
			return bool(sink.pointerMove({.device = device,
										  .target = window,
										  .kind = PointerKind::Virtual,
										  .x = float(15 + 30 * (action.state % 40)),
										  .y = float(15 + 30 * (action.state / 40))}));
		});
		return !schedule.rejected();
	}

	[[nodiscard]] std::string_view consume(AppService& app, UiManager& ui) noexcept {
		auto* record = Access::record(Access::runtime(app), app.mainWindowId());
		if (!record)
			return "missing_window";
		if (!origin)
			return {};
		if (!wheel && consumed &&
			!ui.getPreviousFramesInteraction().isHovered(CLAY_IDI("Rate.Cell", state)))
			return "hover_mismatch";
		int offset = 0;
		for (const auto& event : record->inputState.events()) {
			const auto* scroll = std::get_if<ScrollInputEvent>(&event);
			const auto* move = std::get_if<PointerMoveEvent>(&event);
			if (!scroll && !move)
				continue;
			// GLFW can emit a cursor position on focus changes or window creation.
			// It is not a scheduled move. The model and hover checks below still
			// reject any interference with the virtual pointer's requested state.
			if (move && move->device != device) {
				++externalMoves;
				continue;
			}
			if (consumed >= sent)
				return "external_input";
			auto& action = actions[consumed++];
			if (wheel) {
				if (!scroll || scroll->device != device || scroll->y != float(action.delta))
					return "wheel_order";
				offset += action.delta;
			} else if (!move || move->device != device ||
					   move->x != float(15 + 30 * (action.state % 40)) ||
					   move->y != float(15 + 30 * (action.state / 40)))
				return "move_order";
			action.model = clockNs() - origin;
		}
		if (consumed != sent)
			return "missing_input";
		const auto& input = record->frameInput;
		if (wheel) {
			if (input.scrollY != float(offset))
				return "scroll_state";
			state = static_cast<unsigned>(static_cast<int>(state) - offset);
		} else if (consumed) {
			if (!(input.mouseX >= 0 && input.mouseX < 1200 && input.mouseY >= 0 &&
				  input.mouseY < 750))
				return "external_pointer_outside_grid";
			state = static_cast<unsigned>(input.mouseX / 30) +
					40 * static_cast<unsigned>(input.mouseY / 30);
		}
		return !consumed || state == actions[consumed - 1].state ? "" : "model_state";
	}

	void draw(UiManager& ui) const {
		auto root = box(1280, 840, {16, 24, 32, 255});
		root.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
		CLAY(CLAY_ID("Rate.Root"), root) {
			if (wheel) {
				auto viewport = box(640, 560);
				viewport.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
				viewport.clip = {false, true, true, {0, -28.f * state}};
				CLAY(CLAY_ID("Rate.Viewport"), viewport) {
					for (unsigned index = 0; index < 1000; ++index) {
						CLAY(CLAY_IDI("Rate.Row", index),
							 box(640, 28, {float(48 + index % 192), 90, 130, 255})) {}
					}
				}
			} else {
				for (unsigned row = 0; row < 25; ++row) {
					CLAY(CLAY_IDI("Rate.Line", row), box(1200, 30)) {
						for (unsigned column = 0; column < 40; ++column) {
							const auto index = row * 40 + column;
							const auto id = CLAY_IDI("Rate.Cell", index);
							ui.setPointerPolicy(id, {});
							const auto color = index == state ? Clay_Color{235, 144, 36, 255}
															  : Clay_Color{55, 85, 110, 255};
							CLAY(id, box(30, 30, color)) {}
						}
					}
				}
			}
		}
	}

	[[nodiscard]] bool validateGeometry() const noexcept {
		const auto id = wheel ? CLAY_IDI("Rate.Row", state) : CLAY_IDI("Rate.Cell", state);
		const auto data = Clay_GetElementData(id);
		const auto& bounds = data.boundingBox;
		return data.found && bounds.x == (wheel ? 0.f : 30.f * (state % 40)) &&
			   bounds.y == (wheel ? 0.f : 30.f * (state / 40)) &&
			   bounds.width == (wheel ? 640.f : 30.f) && bounds.height == (wheel ? 28.f : 30.f);
	}

	[[nodiscard]] bool save() const {
		const auto suffix = std::to_string(rate) + ".csv";
		std::ofstream file("actions-" + suffix);
		file << "index,dueNs,deliveredNs,modelNs,responseNs,windowFrame,expectedState\n";
		for (std::size_t index = 0; index < actions.size(); ++index) {
			const auto& action = actions[index];
			file << index << ',' << action.due << ',' << action.delivered << ',' << action.model
				 << ',' << action.response << ',' << action.frame << ',' << action.state << '\n';
		}
		file.close();
		std::ofstream timeline("frames-" + suffix);
		timeline << "atNs,windowFrame,consumed,state\n";
		for (const auto& frame : frames)
			timeline << frame.at << ',' << frame.frame << ',' << frame.consumed << ','
					 << frame.state << '\n';
		timeline.close();
		std::cout << R"({"schemaVersion":1,"rate":)" << rate << R"(,"durationNs":)" << duration
				  << R"(,"offered":)" << sent << R"(,"rejected":)" << schedule.rejected()
				  << R"(,"remaining":)" << schedule.remaining() << R"(,"observed":)" << drawn
				  << R"(,"externalMoves":)" << externalMoves << R"(,"oldestBacklogNs":)"
				  << peakBacklogAge << "}\n";
		return file && timeline && std::cout;
	}
};

class Sweep {
public:
	Sweep(std::span<const unsigned> rates, bool wheel, bool smoke, Profile profile)
		: profile_(profile) {
		trials_.reserve(rates.size() * 2);
		for (const auto rate : rates) {
			trials_.emplace_back(rate, smoke ? 4u : rate * 2, wheel);
			trials_.emplace_back(rate, smoke ? 12u : wheel ? 600u : rate * 10, wheel);
		}
	}

	[[nodiscard]] int run() {
		AppConfig config;
		config.window.width = 1280;
		config.window.height = 840;
		config.window.resizable = false;
		config.window.title = "FlowUi offered input";
		config.prefer_baked_capacities = false;
		applyRenderer(config, profile_);
		const auto result = FlowUi::run(
			config,
			[this](AppService& app, UiManager& ui) noexcept -> Status {
				try {
					if (active_ >= trials_.size())
						return app.requestStop();
					auto& trial = trials_[active_];
					if (auto reason = trial.consume(app, ui); !reason.empty())
						return fail(app, reason);
					trial.draw(ui);
					return ui.frameStatus();
				} catch (...) {
					return unexpectedError(
						detail::currentExceptionError(ErrorSite::AppFrameDispatch));
				}
			},
			[this](AppService& app) -> Status {
				return Access::setFrameObservers(
					app,
					[this](AppService& service, WindowId window) noexcept -> Status {
						if (window != service.mainWindowId() ||
							!trials_[active_].validateGeometry())
							return fail(service, "geometry");
						return {};
					},
					[this](AppService& service, WindowId window) noexcept -> Status {
						return present(service, window);
					});
			});
		const auto* completion = std::get_if<RunCompleted>(&result);
		if (std::holds_alternative<RunAccepted>(result))
			std::_Exit(3);
		if (!completion || !completion->terminalStatus || active_ != trials_.size() ||
			!failure_.empty()) {
			std::cerr << "Input sweep failed at stage " << active_ << " (" << failure_ << ")\n";
			return failure_ == "mode" ? 3 : 4;
		}
		for (std::size_t index = 1; index < trials_.size(); index += 2)
			if (!trials_[index].save())
				return 4;
		return 0;
	}

private:
	[[nodiscard]] Status fail(AppService& service, std::string_view reason) noexcept {
		failure_ = reason;
		return service.requestStop();
	}
	[[nodiscard]] Status present(AppService& app, WindowId window) noexcept {
		const auto now = clockNs();
		auto& owner = Access::runtime(app);
		auto* record = Access::record(owner, window);
		if (!record || window != app.mainWindowId() || record->pendingPresentationCount ||
			record->presentedVisibleFrames != record->acceptedVisibleFrames ||
			record->presentedVisibleFrames != ++seen_)
			return fail(app, "discontinuous_frame");
		auto& renderer = Access::renderer(owner);
		const auto target = renderer.targetSnapshot(record->graphics);
		if (!matchesRenderer(profile_, renderer.presentationMode(record->graphics),
							 target.framesInFlight) ||
			target.activeExtent != PixelExtent{1280, 840})
			return fail(app, "mode");
		auto& trial = trials_[active_];
		if (!trial.origin)
			trial.origin = now;
		if (trial.frames.size() == trial.frames.capacity() ||
			now - trial.origin > trial.duration + 5 * secondNs)
			return fail(app, "drain_or_record_limit");
		trial.frames.emplace_back(Display{now - trial.origin, seen_, trial.consumed, trial.state});
		while (trial.drawn < trial.consumed) {
			auto& action = trial.actions[trial.drawn++];
			action.response = now - trial.origin;
			action.frame = seen_;
		}
		if (!trial.schedule.remaining() && trial.drawn == trial.actions.size() &&
			now - trial.origin >= trial.duration) {
			if (++active_ == trials_.size())
				return app.requestStop();
		} else if (!trial.offer(record->inputState.sink(), window, now))
			return fail(app, "rejected");
		return {};
	}
	Profile profile_;
	std::vector<Trial> trials_;
	std::string_view failure_;
	std::uint64_t seen_{};
	std::size_t active_{};
};
} // namespace input

/** Run a single independent native sweep with absolute deadlines on the owner thread. */
[[nodiscard]] inline int offeredInput(std::span<const unsigned> rates, bool wheel, bool smoke,
									  Profile profile) {
	return input::Sweep(rates, wheel, smoke, profile).run();
}
} // namespace bench
