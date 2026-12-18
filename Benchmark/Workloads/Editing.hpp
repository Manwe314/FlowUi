#pragma once
#include "FlowUi/Private/Core/Runtime/access/RuntimeTestAccess.hpp"
#include "FlowUi/Public/Core/BootStrap/Run.hpp"
#include "FlowUi/Public/Core/UserInterface/UiManager.hpp"
#include "FlowUi/Public/Core/UserInterface/inputFields/InputFieldManager.hpp"
#include "Profiles/Operation.hpp"
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>

namespace bench::editing {
using namespace FlowUi;

struct Sample {
	std::string_view action;
	std::uint64_t durationNs{}, revision{}, digest{}, bytes{}, lines{};
};

[[nodiscard]] inline std::uint64_t digest(std::string_view bytes) noexcept {
	std::uint64_t value = 14695981039346656037ull;
	for (unsigned char byte : bytes)
		value = (value ^ byte) * 1099511628211ull;
	return value;
}

/** Drive a real multiline manager with reversible edits and a private paste payload. */
class Sequence {
public:
	Sequence(bool paste, bool wide, unsigned count, unsigned repeats)
		: paste_(paste), cycles_(repeats) {
		const auto lines = paste ? 128u : count;
		const std::string unit = wide ? "λ" : "x";
		initial_.reserve(128 * lines);
		for (unsigned line = 0; line < lines; ++line) {
			if (line)
				initial_.push_back('\n');
			for (unsigned position = 0; position < 64; ++position)
				initial_.append(unit);
		}
		if (paste) {
			payload_.reserve(count);
			while (payload_.size() < count)
				payload_.append(unit);
		} else
			payload_ = " " + unit;
		appended_ = initial_ + payload_;
		replacement_ = wide ? "β" : "R";
		records_.reserve(repeats * (paste ? 2 : 6));
	}

	[[nodiscard]] int run(unsigned load, Profile profile) {
		AppConfig config;
		config.window.width = 1280;
		config.window.height = 840;
		config.window.title = "FlowUi field operations";
		applyRenderer(config, profile);
		const auto outcome = FlowUi::run(
			config,
			[this](AppService& app, UiManager& ui) noexcept -> Status {
				try {
					if (finished_) {
						const auto diagnostics = app.rendererDiagnostics();
						retired_ = diagnostics && !diagnostics->lost &&
								   !diagnostics->rejectedSubmissionCount &&
								   diagnostics->acceptedSubmissionCount >= records_.size() + 1;
						return app.requestStop();
					}
					if (!step(ui.inputFields())) {
						std::cerr << "Rejected text step " << records_.size() << '\n';
						return app.requestStop();
					}
					Clay_ElementDeclaration marker{};
					marker.layout.sizing = {CLAY_SIZING_FIXED(320), CLAY_SIZING_FIXED(24)};
					marker.backgroundColor = {float(80 + records_.size() % 128), 98, 160, 255};
					CLAY(CLAY_ID("Edit.Marker"), marker) {
						ui.setPointerPolicy(CLAY_ID("Edit.Marker"), {});
					}
					return ui.frameStatus();
				} catch (...) {
					return unexpectedError(
						detail::currentExceptionError(ErrorSite::AppFrameDispatch));
				}
			},
			[this, profile](AppService& app) -> Status {
				using Access = detail::RuntimeTestAccess;
				return Access::setFrameObservers(
					app, {},
					[this, profile](AppService& service, WindowId window) noexcept -> Status {
						auto& owner = Access::runtime(service);
						auto& renderer = Access::renderer(owner);
						const auto* record = Access::record(owner, window);
						if (!record || record->pendingPresentationCount ||
							record->presentedVisibleFrames != records_.size() + 1)
							return service.requestStop();
#if BENCH_RECORDING
						renderer.advanceCompletions();
#else
						if (!matchesRenderer(
								profile, renderer.presentationMode(record->graphics),
								renderer.targetSnapshot(record->graphics).framesInFlight))
							return service.requestStop();
#endif
						return {};
					});
			});
		if (std::holds_alternative<RunAccepted>(outcome))
			std::_Exit(3);
		const auto* completion = std::get_if<RunCompleted>(&outcome);
		if (!completion || !completion->terminalStatus || !finished_ || !retired_)
			return 4;
		std::ofstream file("edits.csv");
		file << "index,action,durationNs,revision,digest,bytes,lines\n";
		for (std::size_t index = 0; index < records_.size(); ++index) {
			const auto& sample = records_[index];
			file << index << ',' << sample.action << ',' << sample.durationNs << ','
				 << sample.revision << ',' << sample.digest << ',' << sample.bytes << ','
				 << sample.lines << '\n';
		}
		file.close();
		std::cout << R"({"schemaVersion":1,"retired":true,"load":)" << load << R"(,"cycles":)"
				  << cycles_ << R"(,"originalDigest":")" << digest(initial_) << "\"}\n";
		return file && std::cout ? 0 : 4;
	}

private:
	[[nodiscard]] bool step(InputFieldManager& fields) {
		const ResourceKey key{"benchmark/edit"};
		const FieldRequest request{
			.initialText = initial_,
			.config = {.mode = TextFieldMode::MultiLine,
					   .transactionDetail = TransactionReportDetail::Reversible},
			.layout = {.viewportWidth = 900, .viewportHeight = 500}};
		if (!initialized_) {
			const auto initial = fields.requestField(key, request);
			auto text = initial.text.copy();
			if (!text || *text != initial_)
				return false;
			fields.requestCaret(key, CaretRequestKind::SetPrimary);
			initialized_ = true;
			return true;
		}
		const unsigned length = paste_ ? 2u : 6u;
		const auto index = records_.size() % length;
		const bool reversed = index == length - 1 || (!paste_ && index == 4);
		const auto expected = index == length - 1 ? std::string_view(initial_)
							  : index == 3		  ? std::string_view(replacement_)
												  : std::string_view(appended_);
		std::string_view action;
		const auto begin = std::chrono::steady_clock::now();
		if (index == 0) {
			action = paste_ ? "paste" : "insert";
			if (paste_ ? !fields.enqueueCommand(TextCommand::Paste, payload_)
					   : !fields.insertTextAtPrimaryCaret(payload_))
				return false;
		} else if (reversed) {
			action = index == length - 1 ? "restore" : "undo";
			const TextReplacement change =
				index == length - 1 ? TextReplacement{{initial_.size(), appended_.size()}, ""}
									: TextReplacement{{0, replacement_.size()}, appended_};
			if (fields.applyEdits(key, std::span{&change, 1}, EditOrigin::ExternalUndo) !=
				EditResult::Applied)
				return false;
		} else if (index == 1) {
			action = "move";
			if (!fields.enqueueCommand(TextCommand::MoveWordLeft))
				return false;
		} else if (index == 2) {
			action = "select";
			if (!fields.enqueueCommand(TextCommand::SelectAll))
				return false;
		} else {
			action = "replace";
			if (!fields.insertTextAtPrimaryCaret(replacement_))
				return false;
		}
		const auto snapshot = fields.requestField(key, request);
		const auto duration = std::chrono::duration_cast<std::chrono::nanoseconds>(
								  std::chrono::steady_clock::now() - begin)
								  .count();
		const auto text = snapshot.text.copy();
		if (!snapshot.hasPrimaryCaret || !text || *text != expected ||
			snapshot.mode != TextFieldMode::MultiLine || snapshot.hasSelection != (index == 2))
			return false;
		if (index == 2 && fields.getSelectedText() != appended_)
			return false;
		if (index == 0 || index == 3 || reversed) {
			if (snapshot.transactions.size() != 1)
				return false;
			const auto& transaction = snapshot.transactions.front();
			if (transaction.origin != (reversed ? EditOrigin::ExternalUndo
									   : paste_ ? EditOrigin::Paste
												: EditOrigin::Programmatic) ||
				transaction.replacements.size() != 1 || transaction.selectionsAfter.size() != 1 ||
				transaction.selectionsAfter[0].headByte != text->size() ||
				transaction.selectionsAfter[0].anchorByte != text->size())
				return false;
			const auto& changed = transaction.replacements.front();
			if (index == 0 && changed.insertedText != payload_)
				return false;
			if (index == 3 && changed.removedText != appended_)
				return false;
		}
		const auto lines = std::count(text->begin(), text->end(), '\n') + 1;
		records_.emplace_back(Sample{action, static_cast<std::uint64_t>(duration),
									 snapshot.revision, digest(*text), text->size(),
									 static_cast<std::uint64_t>(lines)});
		finished_ = records_.size() == cycles_ * length;
		return true;
	}
	std::string initial_, payload_, appended_, replacement_;
	std::vector<Sample> records_;
	bool paste_{}, initialized_{}, finished_{}, retired_{};
	unsigned cycles_{};
};
} // namespace bench::editing
