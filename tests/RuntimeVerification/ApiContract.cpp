#if defined(FLOWUI_VERIFY_FLOW_UMBRELLA)
#include "FlowUi/Public/Core/application/Flow.hpp"
#include "PublicFixture.hpp"
#else
#include "FlowUi.hpp"
#endif
#include "FlowUi/Private/Contracts/application/OrchestratorConcept.hpp"
#include "FlowUi/Private/Providers/application/native/NativeOrchestrator.hpp"

#include <concepts>
#include <cstdlib>
#include <memory>
#include <type_traits>
#include <utility>

#if __has_include("FlowUi/Public/Core/application/App.hpp") || \
				  __has_include("FlowUi/Private/Core/application/AppConstructionBridge.hpp")
#error Legacy application headers must be removed at the cutover.
#endif

namespace {
using namespace FlowUi;

struct MoveOnlyBuilder {
	std::unique_ptr<int> state;
	void operator()(AppService&, UiManager&) {}
};

struct StatusBuilder {
	[[nodiscard]] Status operator()(AppService&, UiManager&) const noexcept { return {}; }
};

struct Setup {
	[[nodiscard]] Status operator()(AppService&) noexcept { return {}; }
};

template <class Builder>
concept CanRun = requires(const AppConfig& config, Builder&& builder) {
	{ run(config, std::forward<Builder>(builder)) } noexcept -> std::same_as<Status>;
	{ run(config, std::forward<Builder>(builder), Setup{}) } noexcept -> std::same_as<Status>;
};

template <class Builder>
concept CanRequest = requires(AppService& service, Builder&& builder, const WindowConfig& window,
							  const WindowConfigOverrides& overrides) {
	{
		service.requestWindow(window, std::forward<Builder>(builder))
	} noexcept -> std::same_as<Result<WindowId>>;
	{
		service.requestWindow(overrides, std::forward<Builder>(builder))
	} noexcept -> std::same_as<Result<WindowId>>;
};

template <class Callback>
concept CanSetUp = requires(const AppConfig& config, Callback&& callback) {
	run(config, StatusBuilder{}, std::forward<Callback>(callback));
};

template <class Config>
concept HasLegacyFactory = requires(Config config) { makeApplication(config); };

template <class Service>
concept HasManualFrame = requires(Service& service) { service.runFrame(); } ||
						 requires(Service& service) { service.runFrame(StatusBuilder{}); } ||
						 requires(Service& service) { service.beginFrame(); } ||
						 requires(Service& service) { service.endFrame(); } ||
						 requires(Service& service) { service.drawFrame(); } ||
						 requires(Service& service) { service.pollEvents(); };

static_assert(CanRun<MoveOnlyBuilder> && CanRun<StatusBuilder&>);
static_assert(CanRequest<MoveOnlyBuilder> && CanRequest<StatusBuilder&>);
static_assert(!CanRun<MoveOnlyBuilder&> && !CanRequest<MoveOnlyBuilder&>);
static_assert(!CanRun<decltype([](UiManager&) {})>);
static_assert(!CanRun<decltype([](AppService&, UiManager&) { return true; })>);
static_assert(!CanRequest<decltype([](AppService&, UiManager&) { return 1; })>);
static_assert(!CanSetUp<decltype([](const AppConfig&) {})>);
static_assert(!CanSetUp<decltype([](AppService&) { return 1; })>);
static_assert(CanSetUp<decltype([](AppService&) {})>);
#if defined(FLOWUI_VERIFY_FLOW_UMBRELLA)
static_assert(requires(AppService& service, const WindowConfigOverrides& overrides) {
	{
		service.requestWindow(overrides, FlowUi::test::runtime::ServiceResourceElement{})
	} noexcept -> std::same_as<Result<WindowId>>;
});
#endif
static_assert(!std::is_default_constructible_v<AppService> &&
			  !std::is_copy_constructible_v<AppService> &&
			  !std::is_move_constructible_v<AppService> && !std::is_copy_assignable_v<AppService> &&
			  !std::is_move_assignable_v<AppService>);
static_assert(!HasLegacyFactory<AppConfig> && !HasManualFrame<AppService>);

struct BorrowingOrchestrator {
	using Runtime = detail::AppRuntime;
	static Status drive(detail::AppRuntime&) noexcept;
};

static_assert(detail::OrchestratorConcept<detail::NativeOrchestrator>);
static_assert(!detail::OrchestratorConcept<BorrowingOrchestrator>);
} // namespace

int main() {
	FlowUi::AppConfig invalid;
	invalid.window.width = 0;
	StatusBuilder builder;
	const auto rejectedBorrow = FlowUi::run(invalid, builder);
	auto callback = [value = std::make_unique<int>(1)](FlowUi::AppService&,
													   FlowUi::UiManager&) mutable { ++*value; };
	const auto rejectedMove = FlowUi::run(invalid, std::move(callback), Setup{});
	return !rejectedBorrow && !rejectedMove ? EXIT_SUCCESS : EXIT_FAILURE;
}
