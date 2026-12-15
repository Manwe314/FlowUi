#include "FlowUi/Private/Providers/application/browser/BrowserOrchestrator.hpp"

#include "FlowUi/Private/Core/application/AppRuntime.hpp"
#include "FlowUi/Private/Core/application/RunSessionAccess.hpp"
#include <chrono>
#include <cstdio>
#include <emscripten/emscripten.h>
#include <limits>

namespace FlowUi::detail {
namespace {

// Each module runs on one browser thread. No callback borrows the runtime or a C++ stack address.
std::unique_ptr<AppRuntime> owner;
std::uint32_t generation = 0;

// clang-format off
EM_JS(int, registerBrowserRun, (unsigned generation), {
	if (typeof document === 'undefined' || typeof requestAnimationFrame !== 'function' ||
		typeof cancelAnimationFrame !== 'function')
		return 0;
	const driver = {};
	try {
		const channel = new MessageChannel();
		let posted = false;
		let timer = null;
		let frame = null;
		let active = true;

		driver.post = () => {
			if (active && !posted) {
				channel.port2.postMessage(null);
				posted = true;
			}
		};
		channel.port1.onmessage = () => {
			posted = false;
			if (active)
				_flowUiBrowserTurn(generation, 0);
		};
		driver.cancel = () => {
			active = false;
			document.removeEventListener('visibilitychange', driver.post);
			channel.port1.close();
			channel.port2.close();
			if (timer !== null)
				clearTimeout(timer);
			if (frame !== null)
				cancelAnimationFrame(frame);
		};
		driver.schedule = (delay, visual) => {
			if (timer !== null) {
				clearTimeout(timer);
				timer = null;
			}
			if (delay === 0) {
				driver.post();
			} else if (delay > 0) {
				const deadline = performance.now() + delay;
				const arm = remaining => {
					const ticket = timer = setTimeout(() => {
						if (!active || timer !== ticket)
							return;
						timer = null;
						const left = deadline - performance.now();
						if (left > 0)
							arm(left);
						else
							_flowUiBrowserTurn(generation, 0);
					}, Math.min(2147483647, Math.ceil(remaining)));
				};
				arm(delay);
			}
			if (!visual || document.hidden) {
				if (frame !== null)
					cancelAnimationFrame(frame);
				frame = null;
			} else if (frame === null) {
				const ticket = frame = requestAnimationFrame(() => {
					if (!active || frame !== ticket)
						return;
					frame = null;
					_flowUiBrowserTurn(generation, document.hidden ? 0 : 1);
				});
			}
		};
		document.addEventListener('visibilitychange', driver.post);
		driver.post();
		Module['flowUiDriver'] = driver;
		Module['flowUiStop'] = () => _flowUiBrowserStop(generation);
		Module['flowUiRetired'] = new Promise(resolve => { driver.resolve = resolve; });
		return 1;
	} catch (error) {
		if (driver.cancel)
			driver.cancel();
		console.error('FlowUi browser registration failed', error);
		return 0;
	}
});

EM_JS(void, postMaintenance, (), {
	Module['flowUiDriver'].post();
});

EM_JS(void, scheduleTurns, (double delay, int visual), {
	Module['flowUiDriver'].schedule(delay, visual);
});

EM_JS(void, cancelTurns, (), {
	Module['flowUiDriver'].cancel();
	delete Module['flowUiStop'];
});

EM_JS(void, signalRetirement, (int code, int site, unsigned nativeCode), {
	const driver = Module['flowUiDriver'];
	delete Module['flowUiDriver'];
	driver.resolve({code, site, nativeCode: nativeCode >>> 0});
});
// clang-format on

void notify(std::uint64_t requestedGeneration) noexcept {
	if (owner && generation == requestedGeneration)
		postMaintenance();
}

[[nodiscard]] Status requestStop(std::uint64_t requestedGeneration) noexcept {
	if (!owner || requestedGeneration != generation)
		return unexpectedError(makeError(ErrorCode::AppUnavailable, ErrorSite::AppInitialize));
	const auto stopped = owner->requestStop();
	if (stopped)
		postMaintenance();
	return stopped;
}

} // namespace

extern "C" [[nodiscard]] EMSCRIPTEN_KEEPALIVE int
flowUiBrowserStop(unsigned requestedGeneration) noexcept {
	const auto status = requestStop(requestedGeneration);
	return status ? 0 : static_cast<int>(status.error().code);
}

extern "C" EMSCRIPTEN_KEEPALIVE void flowUiBrowserTurn(unsigned requestedGeneration,
													   int visual) noexcept {
	if (!owner || requestedGeneration != generation)
		return;
	const auto progress =
		owner->advance(visual ? FrameOpportunity::Available : FrameOpportunity::None);
	if (const auto* terminal = std::get_if<Status>(&progress)) {
		const auto error = *terminal ? FlowUiError{} : terminal->error();
		cancelTurns();
		owner.reset();
		if (error)
			std::fprintf(stderr, "FlowUi stopped with error %u at site %u (%llu, %llu): %s\n",
						 static_cast<unsigned>(error.code), static_cast<unsigned>(error.site),
						 static_cast<unsigned long long>(error.subject),
						 static_cast<unsigned long long>(error.auxiliary), error.message().data());
		signalRetirement(static_cast<int>(error.code), static_cast<int>(error.site),
						 error.nativeCode);
		return;
	}

	const auto& wake = std::get<RuntimeWake>(progress);
	double delay = -1;
	if (wake.maintenanceAt) {
		const auto now = std::chrono::steady_clock::now();
		delay = *wake.maintenanceAt <= now
					? 0
					: std::chrono::duration<double, std::milli>(*wake.maintenanceAt - now).count();
	}
	scheduleTurns(delay, wake.wantsVisualTurn);
}

RunResult BrowserOrchestrator::drive(std::unique_ptr<Runtime> runtime) noexcept {
	if (!runtime)
		return RunRejected{makeError(ErrorCode::AppUnavailable, ErrorSite::AppInitialize)};
	if (owner)
		return RunRejected{
			makeError(ErrorCode::ObjectAlreadyInitialized, ErrorSite::AppInitialize)};
	if (generation == std::numeric_limits<std::uint32_t>::max())
		return RunRejected{makeError(ErrorCode::AppTickSpaceExhausted, ErrorSite::AppInitialize)};
	const auto installed = runtime->installNotifier({++generation, notify});
	if (!installed)
		return RunRejected{installed.error()};
	owner = std::move(runtime);
	if (!registerBrowserRun(generation)) {
		owner.reset();
		return RunRejected{
			makeError(ErrorCode::PlatformInitializationFailed, ErrorSite::AppInitialize)};
	}
	return RunAccepted{RunSessionAccess::create(generation, requestStop)};
}

} // namespace FlowUi::detail
