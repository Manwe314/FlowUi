#include "LaunchFixture.hpp"

#include <cstdlib>
#include <new>
#include <string_view>

namespace {
// Only the launching thread participates. A zero countdown disables injection.
thread_local std::size_t rejectAllocationCountdown = 0;
} // namespace

void* operator new(std::size_t count) {
	if (rejectAllocationCountdown == 0 || --rejectAllocationCountdown != 0) {
		if (auto* memory = std::malloc(std::max(count, std::size_t{1})))
			return memory;
	}
	throw std::bad_alloc();
}

void operator delete(void* memory) noexcept {
	std::free(memory);
}
void operator delete(void* memory, std::size_t) noexcept {
	std::free(memory);
}

// Standard temporary buffers can use nonthrowing allocation and sized deletion.
void* operator new(std::size_t count, const std::nothrow_t&) noexcept {
	try {
		return ::operator new(count);
	} catch (...) {
		return nullptr;
	}
}

void operator delete(void* memory, const std::nothrow_t&) noexcept {
	::operator delete(memory);
}

namespace {
using namespace FlowUi;
using namespace FlowUi::test::runtime;

void verifyColdOwner() {
	LifecycleTrace lifecycle;
	auto observed = configuration();
	unsigned reports = 0;
	observed.errors.observer.sink = {&reports, [](void* context, const ErrorEventView&) noexcept {
										 ++*static_cast<unsigned*>(context);
									 }};
	// Copying a long title forces an allocation before ownership transfer.
	observed.window.title.assign(256, 'x');
	rejectAllocationCountdown = 1;
	const auto rejectedCopy = run(observed, buildFixture, stopFromSetup);
	FLOWUI_RUNTIME_CHECK(rejected(rejectedCopy).code == ErrorCode::AllocationFailed);
	FLOWUI_RUNTIME_CHECK(reports == 1);

	// Fail each allocation through the final cold-owner allocation, including both faces.
	const std::array<std::byte, 3> bytes{};
	observed.ui.defaultFontFamily.faces.resize(2);
	for (auto& face : observed.ui.defaultFontFamily.faces)
		face.baked_data = bytes;
	std::size_t failures = 0;
	for (std::size_t ordinal = 1; ordinal <= 128; ++ordinal) {
		auto launch = makeLaunch(observed, draw, stopFromSetup);
		rejectAllocationCountdown = ordinal;
		auto prepared = detail::prepare(std::move(launch));
		rejectAllocationCountdown = 0;
		if (prepared)
			break;
		++failures;
		FLOWUI_RUNTIME_CHECK(prepared.error().code == ErrorCode::AllocationFailed);
	}
	FLOWUI_RUNTIME_CHECK(failures >= 5 && failures < 128);

	FLOWUI_RUNTIME_CHECK(!recording::RendererService::activeService() && lifecycle.count == 0);
	FLOWUI_RUNTIME_CHECK(completed(run(configuration(), buildFixture, stopFromSetup)));
}
void verifyRootFailures() {
	const auto large = std::string(256, 'x');
	const auto directory = std::filesystem::current_path() / large;
	const auto root = require(ResourceRoot::fromAbsolute(directory));
	const auto exhaust = [](auto&& operation, ErrorSite site) {
		rejectAllocationCountdown = 1;
		const auto result = operation();
		rejectAllocationCountdown = 0;
		FLOWUI_RUNTIME_CHECK(!result && result.error().code == ErrorCode::AllocationFailed &&
							 result.error().site == site);
	};
	exhaust([&] { return ResourceRoot::fromAbsolute(directory); }, ErrorSite::ResourceLocate);
	exhaust([&] { return root.resolve(large); }, ErrorSite::ResourceLocate);
	exhaust([&] { return path_from_utf8(large); }, ErrorSite::ResourceReadFile);
	exhaust([&] { return path_to_utf8(directory); }, ErrorSite::ResourceReadFile);
	FLOWUI_RUNTIME_CHECK(require(root.resolve(large)) == directory / large);
}

} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount != 2)
		return EXIT_FAILURE;
	const std::string_view scenario = arguments[1];
	if (scenario == "allocation")
		verifyColdOwner();
	else if (scenario == "P10")
		verifyRootFailures();
	else
		return EXIT_FAILURE;
	FlowUi::test::checkpoint(scenario);
	return FlowUi::test::finish();
}
