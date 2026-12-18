#include "../../support/Checks.hpp"
#if defined(FLOWUI_VERIFY_FLOW_UMBRELLA)
#include "FlowUi/Public/Core/BootStrap/Flow.hpp"
#include "PublicFixture.hpp"
#else
#include "FlowUi.hpp"
#endif
#include "FlowUi/Private/Contracts/application/OrchestratorConcept.hpp"
#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownTypes.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/application/OrchestratorSelection.hpp"

#if FLOWUI_CONFIG_RENDERER_VULKAN
#include "FlowUi/Public/Providers/renderer/vulkan/Configuration.hpp"
#endif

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

static_assert(requires(const AppService& app) {
	{ app.resources() } noexcept -> std::same_as<AppService::ManagerAccess<const ResourceRoot>>;
});

static_assert(std::same_as<detail::StepResult<false>, Status>);
static_assert(std::same_as<detail::StepResult<true>, Result<detail::RuntimeStep>>);
static_assert(std::same_as<detail::renderer::ReleaseResult<false>,
						   Result<detail::renderer::TerminalReleasePermit>>);
static_assert(std::same_as<detail::renderer::ReleaseResult<true>,
						   Result<detail::renderer::TerminalReleaseProgress>>);
static_assert(!std::is_copy_constructible_v<detail::renderer::TerminalReleaseProgress>);

[[nodiscard]] bool stepResultsPreserveErrors() noexcept {
	const detail::StepResult<false> immediate{};
	const detail::StepResult<true> pending{};
	const detail::StepResult<true> ready = detail::RuntimeStep::Ready;
	const auto cause = makeError(ErrorCode::FrameNotReady, ErrorSite::AppInitialize);
	const detail::StepResult<true> failed = unexpectedError(cause);
	return immediate && !detail::isPending(immediate) && pending && detail::isPending(pending) &&
		   ready && !detail::isPending(ready) && !failed && !detail::isPending(failed) &&
		   failed.error().code == cause.code && failed.error().site == cause.site;
}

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
	{ run(config, std::forward<Builder>(builder)) } noexcept -> std::same_as<RunResult>;
	{ run(config, std::forward<Builder>(builder), Setup{}) } noexcept -> std::same_as<RunResult>;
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

template <class Builder>
concept HasCompletion = requires(const AppConfig& config, Builder&& builder) {
	run(config, std::forward<Builder>(builder), Setup{}, Setup{});
};

static_assert(!HasCompletion<MoveOnlyBuilder>);
static_assert(!std::is_default_constructible_v<RunSession> &&
			  !std::is_default_constructible_v<RunRejected> &&
			  !std::is_constructible_v<bool, RunResult>);
static_assert(std::is_nothrow_move_constructible_v<RunResult> &&
			  std::is_nothrow_copy_constructible_v<RunSession>);

#if FLOWUI_CONFIG_RENDERER_VULKAN
template <class Builder>
concept CanRunTyped =
	requires(const AppConfig& config, const vulkan::Options& options, Builder&& builder) {
		{
			vulkan::run(config, options, std::forward<Builder>(builder))
		} noexcept -> std::same_as<RunResult>;
		{
			vulkan::run(config, options, std::forward<Builder>(builder), Setup{})
		} noexcept -> std::same_as<RunResult>;
	};
static_assert(CanRunTyped<MoveOnlyBuilder> && CanRunTyped<StatusBuilder&>);
static_assert(!CanRunTyped<MoveOnlyBuilder&> && !CanRunTyped<decltype([](UiManager&) {})>);
#endif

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
	static RunResult drive(detail::AppRuntime&) noexcept;
};

struct ThrowingDriver {
	using Runtime = detail::AppRuntime;
	static RunResult drive(std::unique_ptr<Runtime>);
};

struct StatusDriver {
	using Runtime = detail::AppRuntime;
	static Status drive(std::unique_ptr<Runtime>) noexcept;
};

struct MissingOptions {
	using Driver = detail::ActiveOrchestrator;
	static constexpr auto mode = detail::ExecutionMode::Blocking;
	static constexpr auto contractRevision = detail::executionContractRevision;
	static Status validate(const ExecutionOptions&) noexcept;
};

struct ManifestProbe : MissingOptions {
	using Options = ExecutionOptions;
};
struct ForeignOptions : ManifestProbe {
	struct Options {};
};
struct IntegerMode : ManifestProbe {
	static constexpr int mode = 0;
};
struct UnknownMode : ManifestProbe {
	static constexpr auto mode = static_cast<detail::ExecutionMode>(42);
};
template <class Value>
[[nodiscard]] Value runtimeValue(Value value) noexcept {
	return value;
}
struct VariableMode : ManifestProbe {
	static inline const auto mode = runtimeValue(ManifestProbe::mode);
};
struct IntegerRevision : ManifestProbe {
	static constexpr int contractRevision = 1;
};
struct InvalidRevision : ManifestProbe {
	static constexpr std::uint32_t contractRevision = 0u;
};
struct VariableRevision : ManifestProbe {
	static inline const auto contractRevision = runtimeValue(ManifestProbe::contractRevision);
};
struct ThrowingValidation : ManifestProbe {
	static Status validate(const Options&);
};

static_assert(detail::ExecutionManifestConcept<ManifestProbe>);
static_assert(!detail::ExecutionManifestConcept<MissingOptions>);
static_assert(!detail::ExecutionManifestConcept<ForeignOptions>);
static_assert(!detail::ExecutionManifestConcept<IntegerMode>);
static_assert(!detail::ExecutionManifestConcept<UnknownMode>);
static_assert(!detail::ExecutionManifestConcept<VariableMode>);
static_assert(!detail::ExecutionManifestConcept<IntegerRevision>);
static_assert(!detail::ExecutionManifestConcept<InvalidRevision>);
static_assert(!detail::ExecutionManifestConcept<VariableRevision>);
static_assert(!detail::ExecutionManifestConcept<ThrowingValidation>);
static_assert(!detail::OrchestratorConcept<ThrowingDriver>);
static_assert(!detail::OrchestratorConcept<StatusDriver>);
static_assert(detail::OrchestratorConcept<detail::ActiveOrchestrator>);
static_assert(!detail::OrchestratorConcept<BorrowingOrchestrator>);
} // namespace

int main() {
	if (!stepResultsPreserveErrors())
		return EXIT_FAILURE;
	FlowUi::AppConfig invalid;
	invalid.window.width = 0;
	StatusBuilder builder;
	const auto rejectedBorrow = FlowUi::run(invalid, builder);
	auto callback = [value = std::make_unique<int>(1)](FlowUi::AppService&,
													   FlowUi::UiManager&) mutable { ++*value; };
	const auto rejectedMove = FlowUi::run(invalid, std::move(callback), Setup{});
	FLOWUI_CHECK(std::holds_alternative<FlowUi::RunRejected>(rejectedBorrow));
    FLOWUI_CHECK(std::holds_alternative<FlowUi::RunRejected>(rejectedMove));
    FlowUi::test::checkpoint("api_contract");
    return FlowUi::test::finish();
}
