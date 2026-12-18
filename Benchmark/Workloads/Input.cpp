#include "FlowUi/Private/Core/Runtime/input/InputService.hpp"
#include "Workloads/Editing.hpp"
#include "bench/Plan.hpp"
#if !BENCH_RECORDING
#include "Workloads/OfferedInput.hpp"
#endif
#include <charconv>
#include <chrono>
#include <iostream>

namespace {
using namespace FlowUi;
using namespace FlowUi::detail::input;

[[nodiscard]] bool parseNumber(std::string_view text, unsigned& value) noexcept {
	const auto end = text.data() + text.size();
	const auto parsed = std::from_chars(text.data(), end, value);
	return parsed.ec == std::errc{} && parsed.ptr == end;
}

[[nodiscard]] int overflow(unsigned load) {
	InputState state;
	InputService service;
	if (!service.initialize() || !service.registerTarget(MainWindowId, state))
		return 4;
	auto& sink = state.sink();
	const auto capacity = sink.capacity();
	if (load + 1 < capacity || load > capacity + 1)
		return 2;
	const bool overflowing = load > capacity;
	// Leave an active key and gesture, then consume their events so ingress starts empty.
	const auto gesture = [&](bool held) {
		return sink.key({.device = 42, .target = MainWindowId, .key = Key::A, .pressed = held}) &&
			   sink.pointerButton({.device = 42,
								   .target = MainWindowId,
								   .kind = PointerKind::Virtual,
								   .pressed = held,
								   .phase = held ? InputPhase::Begin : InputPhase::End});
	};
	if (!gesture(true) || !service.poll(0))
		return 4;
	auto initial = service.frameInput(state, 0);
	if (!initial || !initial->mouseDown[0] || !service.keyDown(state, Key::A))
		return 4;
	service.beginTick();
	unsigned accepted = 0, rejected = 0;
	const auto begin = std::chrono::steady_clock::now();
	for (unsigned index = 0; index < load; ++index) {
		const auto status = sink.pointerMove({.device = 42,
											  .target = MainWindowId,
											  .kind = PointerKind::Virtual,
											  .x = float(index + 1),
											  .y = 23});
		if (status)
			++accepted;
		else if (index == capacity && status.error().code == ErrorCode::PlatformInputQueueOverflow)
			++rejected;
		else
			return 4;
	}
	const auto result = service.poll(0);
	const auto batch = service.frameInput(state, 0);
	const auto elapsed = std::chrono::duration_cast<std::chrono::nanoseconds>(
							 std::chrono::steady_clock::now() - begin)
							 .count();
	if (!batch || bool(result) == overflowing ||
		accepted != std::min<std::size_t>(load, capacity) || rejected != unsigned(overflowing) ||
		batch->mouseDown[0] == overflowing || service.keyDown(state, Key::A) == overflowing ||
		service.primaryPointerCanceled(state) != overflowing)
		return 4;
	const auto events = state.events();
	if (overflowing) {
		if (result.error().code != ErrorCode::PlatformInputQueueOverflow || events.size() != 1 ||
			!std::holds_alternative<DeviceResetEvent>(events[0]))
			return 4;
	} else {
		if (events.size() != load || batch->mouseX != float(load))
			return 4;
		for (unsigned index = 0; index < load; ++index) {
			const auto* move = std::get_if<PointerMoveEvent>(&events[index]);
			if (!move || move->device != 42 || move->x != float(index + 1))
				return 4;
		}
	}
	if (!overflowing && (!gesture(false) || !service.poll(0) || !service.frameInput(state, 0)))
		return 4;
	for (bool held : {true, false}) {
		service.beginTick();
		if (!gesture(held) || !service.poll(0))
			return 4;
		const auto next = service.frameInput(state, 0);
		if (!next || next->mouseDown[0] != held || service.keyDown(state, Key::A) != held ||
			service.primaryPointerCanceled(state))
			return 4;
	}
	service.unregisterTarget(MainWindowId);
	service.shutdown();
	std::cout << R"({"schemaVersion":1,"case":"input.overflow","load":)" << load
			  << R"(,"capacity":)" << capacity << R"(,"accepted":)" << accepted << R"(,"rejected":)"
			  << rejected << R"(,"elapsedNs":)" << elapsed << R"(,"reset":)" << std::boolalpha
			  << overflowing << R"(,"nextGesture":true,"retired":true})" << '\n';
	return std::cout ? 0 : 4;
}
} // namespace

int main(int argc, char** argv) try {
	if (argc == 2 && std::string_view(argv[1]) == "--list") {
		InputState state;
		std::cout << R"({"schemaVersion":1,"host":")" << bench::hostName << R"(","capacity":)"
				  << state.sink().capacity()
				  << R"(,"cases":["input.overflow","text.edit","text.paste")";
#if !BENCH_RECORDING
		std::cout << R"(,"input.rate","input.wheel")";
#endif
		std::cout << R"(],"profiles":[)";
		for (const auto& entry : bench::profiles) {
			if (&entry != std::begin(bench::profiles))
				std::cout << ',';
			std::cout << '"' << entry.name << '"';
		}
		std::cout << "]}\n";
		return std::cout ? 0 : 4;
	}
	auto profile = bench::operationProfile(BENCH_RECORDING ? "recording" : "native-immediate");
	if (!profile)
		profile = bench::profiles[0];
	if (argc >= 3 && std::string_view(argv[1]) == "--profile") {
		profile = bench::operationProfile(argv[2]);
		argc -= 2;
		argv += 2;
	}
	if (!profile)
		return 2;
	if (argc == 3 && std::string_view(argv[1]) == "input.overflow") {
		unsigned count = 0;
		return parseNumber(argv[2], count) ? overflow(count) : 2;
	}
	if (argc == 5 &&
		(std::string_view(argv[1]) == "text.edit" || std::string_view(argv[1]) == "text.paste")) {
		const bool paste = std::string_view(argv[1]) == "text.paste";
		const std::string_view variant = argv[2];
		unsigned load = 0, cycles = 0;
		if ((variant != "ascii" && variant != "multibyte") || !parseNumber(argv[3], load) ||
			!parseNumber(argv[4], cycles) || load < 16 || load > (paste ? 16384u : 4096u) ||
			load % 2 || cycles < 1 || cycles > (BENCH_RECORDING ? 3u : 33u))
			return 2;
		return bench::editing::Sequence(paste, variant == "multibyte", load, cycles)
			.run(load, *profile);
	}
#if !BENCH_RECORDING
	if (argc >= 4 && argc <= 10) {
		const std::string_view name = argv[1], protocol = argv[2];
		if ((name != "input.rate" && name != "input.wheel") ||
			(protocol != "smoke" && protocol != "survey"))
			return 2;
		const bool wheel = name == "input.wheel";
		std::vector<unsigned> rates;
		rates.reserve(argc - 3);
		for (int index = 3; index < argc; ++index) {
			unsigned rate = 0;
			if (!parseNumber(argv[index], rate) || rate < (wheel ? 15u : 60u) ||
				rate > (wheel ? 240u : 4000u) || (!rates.empty() && rates.back() >= rate))
				return 2;
			rates.emplace_back(rate);
		}
		return bench::offeredInput(rates, wheel, protocol == "smoke", *profile);
	}
#endif
	return 2;
} catch (const std::exception& failure) {
	std::cerr << failure.what() << '\n';
	return 4;
}
