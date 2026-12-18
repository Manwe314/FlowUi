#include "support/Checks.hpp"
#include "workloads/editor/Model.hpp"

#include <array>
#include <charconv>
#include <random>
#include <span>

namespace verification::editor {
namespace {
using namespace FlowUi::test;

struct Step {
	Command command;
	unsigned window;
};

struct Expected {
	std::array<bool, 2> alive{true, true};
	RecordId selected = 0;
	RecordId popup = 0;
	unsigned deletions = 0;
	bool confirming = false;

	/** The oracle has no display order and no references to application code. */
	[[nodiscard]] bool accepts(Command command) const noexcept {
		if (confirming)
			return command.operation == Operation::cancel;
		if (popup)
			return command.operation == Operation::dismiss;
		switch (command.operation) {
		case Operation::select:
		case Operation::erase:
		case Operation::menu:
			return alive[command.subject - 42];
		case Operation::close:
			return true;
		default:
			return false;
		}
	}

	void advance(Command command) noexcept {
		const auto id = command.subject;
		switch (command.operation) {
		case Operation::select:
			selected = id;
			break;
		case Operation::menu:
			popup = id;
			break;
		case Operation::dismiss:
			popup = 0;
			break;
		case Operation::erase:
			alive[id - 42] = false;
			selected = id == selected ? 0 : selected;
			++deletions;
			break;
		case Operation::close:
			confirming = true;
			break;
		case Operation::cancel:
			confirming = false;
			break;
		default:
			break;
		}
	}

	[[nodiscard]] std::string_view mismatch(const Model& actual) const noexcept {
		if (selected != actual.selected)
			return "generated.selection";
		if (popup != actual.menuOwner)
			return "generated.popup";
		if (deletions != actual.deletes.size())
			return "generated.delete_callbacks";
		if (confirming != actual.confirming)
			return "generated.confirmation";
		if (actual.order.size() != 2 - deletions)
			return "generated.count";
		for (unsigned index = 0; index < alive.size(); ++index) {
			const auto present = std::ranges::find(actual.order, 42 + index) != actual.order.end();
			if (present != alive[index])
				return "generated.identity";
		}
		return {};
	}
};

constexpr std::array alphabet{
	Command{42, Operation::select}, Command{43, Operation::select}, Command{42, Operation::menu},
	Command{43, Operation::menu},	Command{42, Operation::erase},	Command{43, Operation::erase},
	Command{0, Operation::dismiss}, Command{0, Operation::close},	Command{0, Operation::cancel}};

struct State {
	std::array<Model, 2> actual{Model{2}, Model{2}};
	std::array<Expected, 2> expected{};

	[[nodiscard]] std::string_view advance(Step step) {
		expected[step.window].advance(step.command);
		actual[step.window].apply(step.command);
		if (auto mismatch = expected[0].mismatch(actual[0]); !mismatch.empty())
			return mismatch;
		return expected[1].mismatch(actual[1]);
	}
};

struct Coverage {
	static constexpr unsigned actions = alphabet.size() * 2;
	std::array<std::array<unsigned, actions>, actions> pairs{};
	std::array<unsigned, actions> visits{};
	unsigned prefixes = 0;
};

void printTrace(std::span<const Step> trace) {
	for (const auto& step : trace)
		std::printf(" %u/%u/%u", step.window, unsigned(step.command.operation),
					step.command.subject);
	std::puts("");
}

constexpr std::size_t traceLimit = 64;

/** Validate prerequisites using only the independent model before entering application code. */
[[nodiscard]] bool legal(std::span<const Step> trace) noexcept {
	std::array<Expected, 2> windows{};
	for (auto step : trace) {
		if (step.window >= windows.size() ||
			std::ranges::none_of(alphabet,
								 [step](Command command) {
									 return command.operation == step.command.operation &&
											command.subject == step.command.subject;
								 }) ||
			!windows[step.window].accepts(step.command))
			return false;
		windows[step.window].advance(step.command);
	}
	return !trace.empty();
}

[[nodiscard]] std::string_view runTrace(std::span<const Step> trace) {
	State state;
	for (auto step : trace)
		if (auto failure = state.advance(step); !failure.empty())
			return failure;
	return {};
}

/** Delete consecutive chunks, then simplify window and subject IDs. Each candidate starts
 * from a fresh pair of models. Losing prerequisites never counts as reproducing the bug. */
[[nodiscard]] std::vector<Step> minimize(std::span<const Step> input, std::string_view assertion,
										 auto replay) {
	std::vector<Step> reduced(input.begin(), input.end());
	const auto preserves = [&](std::span<const Step> candidate) {
		return legal(candidate) && replay(candidate) == assertion;
	};
	for (std::size_t width = reduced.size() / 2; width; width /= 2) {
		for (std::size_t start = 0; start + width <= reduced.size();) {
			auto candidate = reduced;
			candidate.erase(candidate.begin() + start, candidate.begin() + start + width);
			if (preserves(candidate))
				reduced = std::move(candidate);
			else
				++start;
		}
	}
	for (auto& step : reduced) {
		if (step.window == 1) {
			step.window = 0;
			if (!preserves(reduced))
				step.window = 1;
		}
		if (step.command.subject == 43) {
			step.command.subject = 42;
			if (!preserves(reduced))
				step.command.subject = 43;
		}
	}
	return reduced;
}

void reportFailure(std::string_view assertion, std::span<const Step> trace) {
	std::printf("[event] original-trace");
	printTrace(trace);
	auto minimal = minimize(trace, assertion, runTrace);
	std::printf("[event] minimal-trace");
	printTrace(minimal);
	std::fflush(stdout);
	requireCheck(false, assertion);
}

[[nodiscard]] bool number(std::string_view text, unsigned& value) noexcept {
	const auto result = std::from_chars(text.begin(), text.end(), value);
	return result.ec == std::errc{} && result.ptr == text.end();
}

[[nodiscard]] int replay(std::string_view encoded) {
	std::vector<Step> trace;
	trace.reserve(traceLimit);
	while (!encoded.empty()) {
		auto token = encoded.substr(0, encoded.find(' '));
		const auto first = token.find('/');
		const auto second = token.rfind('/');
		unsigned window, operation, subject;
		if (trace.size() == traceLimit || first == second ||
			!number(token.substr(0, first), window) ||
			!number(token.substr(first + 1, second - first - 1), operation) ||
			operation > unsigned(Operation::save) || !number(token.substr(second + 1), subject))
			return 2;
		trace.emplace_back(Step{{subject, static_cast<Operation>(operation)}, window});
		encoded.remove_prefix(std::min(token.size() + 1, encoded.size()));
	}
	if (!legal(trace))
		return 2;
	checkpoint("ready");
	std::printf("[event] replay");
	printTrace(trace);
	State state;
	for (std::size_t index = 0; index < trace.size(); ++index) {
		const auto failure = state.advance(trace[index]);
		if (!failure.empty())
			reportFailure(failure, std::span(trace).first(index + 1));
		FLOWUI_CHECK(failure.empty());
	}
	checkpoint("verified");
	checkpoint("retired");
	return finish();
}

void verifyReducer() {
	constexpr std::array trace{Step{{42, Operation::select}, 0}, Step{{43, Operation::menu}, 1},
							   Step{{0, Operation::dismiss}, 1}, Step{{42, Operation::erase}, 0}};
	const auto reduced = minimize(trace, "dismiss", [](std::span<const Step> candidate) {
		for (auto step : candidate)
			if (step.command.operation == Operation::dismiss)
				return "dismiss";
		return "different_failure";
	});
	FLOWUI_CHECK(reduced.size() == 2 && legal(reduced));
	FLOWUI_CHECK(reduced.front().command.operation == Operation::menu);
	FLOWUI_CHECK(reduced.back().command.operation == Operation::dismiss);
}

void explore(const State& source, std::array<Step, 4>& trace, Coverage& coverage,
			 unsigned depth = 0, unsigned previous = 0) {
	for (unsigned index = 0; index < Coverage::actions; ++index) {
		const Step step{alphabet[index % alphabet.size()], index / unsigned(alphabet.size())};
		if (!source.expected[step.window].accepts(step.command))
			continue;
		State branch = source;
		trace[depth] = step;
		if (auto failure = branch.advance(step); !failure.empty())
			reportFailure(failure, std::span(trace).first(depth + 1));
		++coverage.visits[index];
		++coverage.prefixes;
		if (depth)
			++coverage.pairs[previous][index];
		if (depth + 1 < trace.size())
			explore(branch, trace, coverage, depth + 1, index);
	}
}

[[nodiscard]] int generate(unsigned seed) {
	checkpoint("ready");
	verifyReducer();
	Coverage coverage;
	std::array<Step, 4> prefix{};
	explore(State{}, prefix, coverage);
	unsigned pairs = 0;
	for (const auto& row : coverage.pairs)
		pairs += std::ranges::count_if(row, [](auto count) { return count != 0; });
	std::printf("[event] legal prefixes=%u consecutive pairs=%u\n", coverage.prefixes, pairs);
	FLOWUI_CHECK(std::ranges::all_of(coverage.visits, [](auto visits) { return visits != 0; }));
	for (unsigned trace = 0; trace < 32; ++trace) {
		std::mt19937 generator(seed + trace);
		std::array<Step, traceLimit> sequence{};
		State state;
		for (unsigned index = 0; index < sequence.size(); ++index) {
			auto& step = sequence[index];
			step.window = generator() % state.actual.size();
			std::array<Command, alphabet.size()> legal{};
			unsigned count = 0;
			for (auto command : alphabet)
				if (state.expected[step.window].accepts(command))
					legal[count++] = command;
			FLOWUI_CHECK(count);
			step.command = legal[generator() % count];
			if (auto failure = state.advance(step); !failure.empty())
				reportFailure(failure, std::span(sequence).first(index + 1));
		}
		std::printf("[event] seed=%u trace", seed + trace);
		printTrace(sequence);
	}
	checkpoint("verified");
	checkpoint("retired");
	return finish();
}
} // namespace
} // namespace verification::editor

int main(int argc, char** argv) {
	using namespace verification::editor;
	if (argc != 2)
		return 2;
	if (const auto* trace = std::getenv("FLOWUI_TEST_TRACE"))
		return replay(trace);
	const auto* overrideSeed = std::getenv("FLOWUI_TEST_TRACE_SEED");
	unsigned seed{};
	if (!number(overrideSeed ? overrideSeed : argv[1], seed))
		return 2;
	return generate(seed);
}
