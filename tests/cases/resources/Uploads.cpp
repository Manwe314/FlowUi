#include "../runtime/PublicFixture.hpp"
#include "FlowUi/Private/Core/Service/managers/fonts/FontCatalogController.hpp"
#if FLOWUI_CONFIG_ICON_MANAGER
#include "FlowUi/Private/Core/Service/managers/icons/IconManagerAccess.hpp"
#endif
#include <array>

namespace {
using namespace FlowUi;
using test::runtime::completed;
namespace storage = detail::storage;
using State = storage::ResourceState;
using Step = detail::RuntimeStep;

struct TransferResults {
	std::array<State, 5> states{};

	[[nodiscard]] State uploadState(storage::UploadTicket ticket) const noexcept {
		FLOWUI_RUNTIME_CHECK(ticket && ticket.value < states.size());
		return states[ticket.value];
	}
};

void verifyAtlas() {
	detail::manager_storage::StartupAtlasUploads<true> uploads;
	TransferResults transfers;
	constexpr storage::ImageHandle first{1, 1};
	constexpr storage::ImageHandle replacement{2, 1};
	uploads.capture([&] {
		uploads.reserve(4);
		uploads.publish({1}, first, 0);
		uploads.publish({2}, replacement, 0);
		uploads.publish({3}, replacement, 2);
		uploads.publish({4}, replacement, 3);
		uploads.truncate(3);
	});
	transfers.states = {State::Invalid, State::Failed, State::Uploading, State::Failed,
						State::Failed};
	const auto failed = uploads.check(transfers, replacement);
	FLOWUI_RUNTIME_CHECK(!failed && failed.error().site == ErrorSite::FontPublishAtlas &&
						 failed.error().subject == 3);
	transfers.states[3] = State::Ready;
	for (unsigned turn = 0; turn < 2; ++turn)
		FLOWUI_RUNTIME_CHECK(detail::isPending(uploads.check(transfers, replacement)));
	transfers.states[2] = State::Ready;
	const auto ready = uploads.check(transfers, replacement);
	FLOWUI_RUNTIME_CHECK(ready && *ready == Step::Ready);
	uploads.publish({4}, replacement, 0);
	FLOWUI_RUNTIME_CHECK(*uploads.check(transfers, first) == Step::Ready);
}

void verifyIconClear() {
#if FLOWUI_CONFIG_ICON_MANAGER
	TransferResults transfers;
	storage::UploadTicket clear{1};
	const auto poll = [&] {
		return detail::icon::IconManagerAccess::checkStartupClear(transfers, clear);
	};
	for (const auto state : {State::Queued, State::Uploading}) {
		transfers.states[1] = state;
		FLOWUI_RUNTIME_CHECK(detail::isPending(poll()) && clear.value == 1);
	}
	transfers.states[1] = State::Failed;
	const auto failure = poll();
	FLOWUI_RUNTIME_CHECK(!failure && failure.error().site == ErrorSite::IconPublishAtlas &&
						 failure.error().code == ErrorCode::ResourcePublicationFailed);
	transfers.states[1] = State::Ready;
	const auto ready = poll();
	FLOWUI_RUNTIME_CHECK(ready && *ready == Step::Ready && !clear);
	transfers.states[1] = State::Failed;
	FLOWUI_RUNTIME_CHECK(*poll() == Step::Ready);
#else
	const auto result = run(AppConfig{}, test::runtime::buildFixture, [](AppService& app) {
		FLOWUI_RUNTIME_CHECK(app.fonts());
		return app.requestStop();
	});
	FLOWUI_RUNTIME_CHECK(completed(result));
#endif
}

void verifyAction() {
	static_assert(UiActionCall::InlineBytes >= 16);
	const auto result = run(AppConfig{}, test::runtime::buildFixture, [](AppService& app) {
		static std::array<std::uint64_t, 2> received{};
		constexpr auto operation =
			UiAction("test.resource.values",
					 [](std::uint64_t left, std::uint64_t right) { received = {left, right}; });
		constexpr std::array<std::uint64_t, 2> expected{0x1122334455667788ULL,
														0xaabbccddeeff0011ULL};
		auto& actions = app.actions()->get();
		const auto call = actions.uiActions().make(operation, expected.front(), expected.back());
		FLOWUI_RUNTIME_CHECK(call && actions.invoke(*call) == ActionInvocationStatus::Invoked &&
							 received == expected);
		return app.requestStop();
	});
	FLOWUI_RUNTIME_CHECK(completed(result));
}
} // namespace

int main(int argumentCount, char** arguments) {
	if (argumentCount != 2)
		return EXIT_FAILURE;
	const std::string_view scenario = arguments[1];
	if (scenario == "C03")
		verifyAction();
	else if (scenario == "C10")
		verifyAtlas();
	else if (scenario == "C11")
		verifyIconClear();
	else
		return EXIT_FAILURE;
	FlowUi::test::checkpoint(scenario);
    return FlowUi::test::finish();
}
