#include "HeadlessVulkanFixture.hpp"
#include "TestHarness.hpp"

#include <iostream>
#include <stdexcept>

#include "FlowUi/Private/Core/managers/actions/ActionManagerAccess.hpp"
#include "FlowUi/Private/Core/managers/storage/StorageBinding.hpp"
#include <FlowUi/Public/Core/application/Flow.hpp>
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_ERROR_LEVEL > 0
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#endif

namespace {

constexpr auto kIncrement = FlowUi::ResourceKey{"tests.actions.increment"};
constexpr auto kCompute = FlowUi::ResourceKey{"tests.actions.compute"};
constexpr auto kReentrant = FlowUi::ResourceKey{"tests.actions.reentrant_unbind"};
constexpr auto kThrow = FlowUi::ResourceKey{"tests.actions.throw"};
constexpr auto kFailure = FlowUi::ResourceKey{"tests.actions.failure_injection"};

class ActionStore {
public:
	explicit ActionStore(FlowUi::test::HeadlessVulkanFixture& vulkan)
		: storage_(vulkan.resourceOps()) {
		vulkan.configureStorage(storage_);
		FlowUi::detail::storage::StorageConfig config{};
		config.initialPersistentCpuBytes = 4096;
		config.expectedPersistentRecords = 32;
		storage_.initialize(config);
		storageBinding_.bind(storage_);
		FlowUi::detail::action::ActionManagerAccess::init(manager_, app_, storageBinding_);
	}

	~ActionStore() {
		FlowUi::detail::action::ActionManagerAccess::destroy(manager_);
		storage_.shutdown();
	}

	FlowUi::ActionManager& manager() noexcept { return manager_; }
	FlowUi::detail::storage::ActiveStorageSystem& storage() noexcept { return storage_; }

private:
	FlowUi::App app_;
	FlowUi::detail::storage::ActiveStorageSystem storage_;
	FlowUi::detail::storage::StorageBinding storageBinding_;
	FlowUi::ActionManager manager_;
};

void increment(int* value) { ++*value; }
int add(int* left, int* right) { return *left + *right; }
void unbindSelf(FlowUi::AppActions* actions, FlowUi::ResourceKey* key, int* count) {
	++*count;
	(void)actions->unbind(*key);
}
void throwAction() { throw std::runtime_error("action failure"); }

void testBindSelectInvokeAndAvailability(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	ActionStore store(vulkan);
	auto& actions = store.manager().appActions();
	int value = 0;
	const auto boundResult = actions.bind(kIncrement, &increment, &value);
	FLOWUI_CHECK(boundResult);
	const auto bound = boundResult.value();
	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.isBound(kIncrement)));
	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.select(kIncrement)).id == bound.id);
	FLOWUI_CHECK(store.manager().invoke(FlowUi::ActionCall{bound}) ==
		FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(value == 1);

	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.setAvailability(kIncrement, {.enabled = false})));
	FLOWUI_CHECK(!store.manager().availability(FlowUi::ActionCall{bound}).enabled);
	FLOWUI_CHECK(actions.invoke(bound) == FlowUi::ActionInvocationStatus::Disabled);
	FLOWUI_CHECK(value == 1);
	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.setAvailability(kIncrement, {.enabled = true})));
	FLOWUI_CHECK(actions.invoke(bound) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(value == 2);
	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.unbind(kIncrement)));
	FLOWUI_CHECK(actions.invoke(bound) == FlowUi::ActionInvocationStatus::Unbound);
	FLOWUI_CHECK(!::FlowUi::test::requireValue(actions.unbind(kIncrement)));
}

void testResourceSelectorsAndRetainedCalls(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	ActionStore store(vulkan);
	auto& actions = store.manager().appActions();
	const auto invalid = actions.select(FlowUi::ResourceKey{});
	FLOWUI_CHECK(!invalid && invalid.error().code == FlowUi::ErrorCode::InvalidResourceKey);
	const auto wrongDomain =
		actions.select(FlowUi::ResourceKey{"same"}.withDomain(FlowUi::ResourceDomain::Icon));
	FLOWUI_CHECK(!wrongDomain &&
				 wrongDomain.error().code == FlowUi::ErrorCode::ResourceKindMismatch);
	const auto wrongWindow = actions.isBound(FlowUi::ResourceKey{"same"}.inWindow(5));
	FLOWUI_CHECK(!wrongWindow &&
				 wrongWindow.error().code == FlowUi::ErrorCode::ResourceWindowMismatch);
	std::string selectedName = "runtime-retained-action";
	const auto selected = actions.select(FlowUi::ResourceKey::fromName(selectedName));
	FLOWUI_CHECK(selected);
	FLOWUI_CHECK(!::FlowUi::test::requireValue(
		actions.isBound(FlowUi::ResourceKey::fromName(selectedName))));
	selectedName.assign(512, 'x');
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Unbound);
	int count = 0;
	constexpr FlowUi::ResourceKey actionKey{"runtime-retained-action"};
	constexpr auto qualifiedKey = actionKey.withDomain(FlowUi::ResourceDomain::AppAction);
	const auto bound = actions.bind(qualifiedKey, &increment, &count);
	FLOWUI_CHECK(bound);
	FLOWUI_CHECK(bound->id == selected->id);
	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.isBound(actionKey)));
	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.isBound(qualifiedKey)));
	const auto duplicate = actions.bind(actionKey, &increment, &count);
	FLOWUI_CHECK(!duplicate && duplicate.error().code == FlowUi::ErrorCode::ActionAlreadyBound);
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(count == 1);
	FLOWUI_CHECK(::FlowUi::test::requireValue(
		actions.setAvailability(qualifiedKey, {.enabled = false})));
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Disabled);
	FLOWUI_CHECK(::FlowUi::test::requireValue(
		actions.setAvailability(actionKey, {.enabled = true})));
	int replacementCount = 0;
	const auto replacement = actions.rebind(actionKey, &increment, &replacementCount);
	FLOWUI_CHECK(replacement);
	FLOWUI_CHECK(replacement->id == selected->id);
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(replacementCount == 1 && count == 1);
	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.unbind(qualifiedKey)));
	FLOWUI_CHECK(!::FlowUi::test::requireValue(actions.isBound(actionKey)));
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Unbound);
	FLOWUI_CHECK(actions.bind("runtime-retained-action", &increment, &count));
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(count == 2);
	const auto invalidDescriptor = actions.bind(
		FlowUi::AppActionDescriptor{
			.key = actionKey.withDomain(FlowUi::ResourceDomain::Icon)},
		&increment, &count);
	FLOWUI_CHECK(!invalidDescriptor &&
				 invalidDescriptor.error().code == FlowUi::ErrorCode::ResourceKindMismatch);
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(selected->debugName == "runtime-retained-action");
#endif
}

#if FLOW_UI_DEV_MODE
void testDescriptorSpellingAndDeveloperCalls(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	ActionStore store(vulkan);
	auto& manager = store.manager();
	auto& actions = manager.appActions();
	int count = 0;
	std::string authoredName = "runtime-action-with-custom-label";
	std::string displayLabel = "Run document command";
	const auto bound = actions.bind(
		FlowUi::AppActionDescriptor{
			.key = FlowUi::ResourceKey::fromName(authoredName), .debugName = displayLabel},
		&increment, &count);
	FLOWUI_CHECK(bound);
	authoredName.assign(512, 'x');
	displayLabel.assign(512, 'y');
	FLOWUI_CHECK(bound->debugName == "runtime-action-with-custom-label");
	bool visited = false;
	const auto visit = manager.visitDevActions(
		&visited, [](void* userData, const FlowUi::ActionManager::DevActionView& view) {
			FLOWUI_CHECK(view.debug.kind == FlowUi::ActionCallKind::App);
			FLOWUI_CHECK(view.debug.appKey.value ==
						 FlowUi::ResourceKey{"runtime-action-with-custom-label"}.value);
			FLOWUI_CHECK(view.debug.appKey.domain == FlowUi::ResourceDomain::AppAction);
			FLOWUI_CHECK(view.debug.appKey.window == FlowUi::InvalidWindowId);
			FLOWUI_CHECK(view.debug.appKey.debugName == "runtime-action-with-custom-label");
			FLOWUI_CHECK(view.debug.debugName == "Run document command");
			FLOWUI_CHECK(view.debug.bound && view.reconstructable);
			*static_cast<bool*>(userData) = true;
			return true;
		});
	FLOWUI_CHECK(visit && *visit && visited);
	const auto reconstructed = manager.makeDevActionCall(FlowUi::ActionCallKind::App, bound->id);
	FLOWUI_CHECK(reconstructed);
	const auto debug = manager.debugInfo(*reconstructed);
	FLOWUI_CHECK(debug);
	FLOWUI_CHECK(debug->appKey.debugName == "runtime-action-with-custom-label");
	FLOWUI_CHECK(debug->debugName == "Run document command");
	FLOWUI_CHECK(manager.invoke(*reconstructed) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(count == 1);
	int replacementCount = 0;
	FLOWUI_CHECK(actions.rebind("runtime-action-with-custom-label", &increment, &replacementCount));
	FLOWUI_CHECK(manager.invoke(*reconstructed) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(replacementCount == 1 && count == 1);
	FLOWUI_CHECK(::FlowUi::test::requireValue(actions.unbind("runtime-action-with-custom-label")));
	FLOWUI_CHECK(manager.invoke(*reconstructed) == FlowUi::ActionInvocationStatus::Unbound);
	const auto unboundDebug = manager.debugInfo(*reconstructed);
	FLOWUI_CHECK(unboundDebug &&
				 unboundDebug->appKey.debugName == "runtime-action-with-custom-label");
}
#endif

#if FLOW_UI_DEV_MODE && FLOWUI_DEV_ERROR_LEVEL > 0
void testOwnedMissingActionEvidence(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	ActionStore store(vulkan);
	FlowUi::devSystems::DevErrorMonitoring monitoring;
	auto& actions = store.manager().appActions();
	std::string requestedName(320, 'a');
	requestedName.append("-missing-action");
	const std::string expectedName = requestedName;
	const auto selected = actions.select(FlowUi::ResourceKey::fromName(requestedName));
	FLOWUI_CHECK(selected);
	requestedName.assign(600, 'x');
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Unbound);
	const auto firstEvidence = monitoring.resourceRequestSnapshot();
	FLOWUI_CHECK(firstEvidence.size() == 1);
	FLOWUI_CHECK(firstEvidence.front().requestedName == expectedName);
	FLOWUI_CHECK(firstEvidence.front().key.domain == FlowUi::ResourceDomain::AppAction);
	FLOWUI_CHECK(firstEvidence.front().occurrence != 0);
	int count = 0;
	FLOWUI_CHECK(actions.bind(FlowUi::ResourceKey::fromName(expectedName), &increment, &count));
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(
		::FlowUi::test::requireValue(actions.unbind(FlowUi::ResourceKey::fromName(expectedName))));
	FLOWUI_CHECK(actions.invoke(*selected) == FlowUi::ActionInvocationStatus::Unbound);
	const auto repeatedEvidence = monitoring.resourceRequestSnapshot();
	FLOWUI_CHECK(repeatedEvidence.size() == 2);
	FLOWUI_CHECK(repeatedEvidence.back().occurrence != firstEvidence.front().occurrence);
	monitoring.clearResourceRequests();
	FLOWUI_CHECK(firstEvidence.front().requestedName == expectedName);
}
#endif

void testResultsReplacementAndFailures(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	ActionStore store(vulkan);
	auto& actions = store.manager().appActions();
	int left = 20;
	int right = 22;
	const auto selectedResult = actions.bind(
		{.key = kCompute, .debugName = "Compute answer"}, &add, &left, &right);
	FLOWUI_CHECK(selectedResult);
	const auto selected = selectedResult.value();
	const auto result = actions.invokeFor<int>(selected);
	FLOWUI_CHECK(result);
	FLOWUI_CHECK(result.value() == 42);
	const auto mismatch = actions.invokeFor<float>(selected);
	FLOWUI_CHECK(!mismatch);
	FLOWUI_CHECK(mismatch.error() == FlowUi::ActionInvokeError::ResultTypeMismatch);
	const auto duplicate = actions.bind(kCompute, &add, &left, &right);
	FLOWUI_CHECK(!duplicate);
	FLOWUI_CHECK(duplicate.error().code == FlowUi::ErrorCode::ActionAlreadyBound);

	left = 1;
	right = 2;
	const auto reboundResult = actions.rebind(
		{.key = kCompute, .debugName = "Compute replacement"}, &add, &left, &right);
	FLOWUI_CHECK(reboundResult);
	const auto rebound = reboundResult.value();
	FLOWUI_CHECK(rebound.id == selected.id);
	FLOWUI_CHECK(actions.invokeFor<int>(selected).value() == 3);
	FLOWUI_CHECK(actions.invoke(selected) == FlowUi::ActionInvocationStatus::Invoked);
}

void testReentrantUnbindAndExceptions(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	ActionStore store(vulkan);
	auto& actions = store.manager().appActions();
	int count = 0;
	auto* actionSurface = &actions;
	FlowUi::ResourceKey key = kReentrant;
	const auto selfResult = actions.bind(kReentrant, &unbindSelf, actionSurface, &key, &count);
	FLOWUI_CHECK(selfResult);
	const auto self = selfResult.value();
	FLOWUI_CHECK(actions.invoke(self) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(count == 1);
	FLOWUI_CHECK(!actions.isBound(self));
	FLOWUI_CHECK(actions.invoke(self) == FlowUi::ActionInvocationStatus::Unbound);

	const auto throwingResult = actions.bind(kThrow, &throwAction);
	FLOWUI_CHECK(throwingResult);
	const auto throwing = throwingResult.value();
	bool caughtOriginal = false;
	try {
		(void)actions.invoke(throwing);
	} catch (const std::runtime_error& exception) {
		caughtOriginal = std::string_view(exception.what()) == "action failure";
	}
	FLOWUI_CHECK(caughtOriginal);
	FLOWUI_CHECK(actions.isBound(throwing));
}

struct TransferFailure { int marker; };
struct ThrowingResult {
	inline static int destructions = 0;
	ThrowingResult() = default;
	ThrowingResult(const ThrowingResult&) = delete;
	ThrowingResult(ThrowingResult&&) { throw TransferFailure{73}; }
	~ThrowingResult() noexcept { ++destructions; }
};
ThrowingResult makeThrowingResult(int* invocations) {
	++*invocations;
	return {};
}
void testResultTransferFailure(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	ActionStore store(vulkan);
	int invocations = 0;
	ThrowingResult::destructions = 0;
	const auto call = ::FlowUi::test::requireValue(store.manager().appActions().bind(
		FlowUi::ResourceKey{"tests.actions.throwing_result"}, &makeThrowingResult, &invocations));
	bool caughtOriginal = false;
	try {
		(void)store.manager().appActions().invokeFor<ThrowingResult>(call);
	} catch (const TransferFailure& failure) {
		caughtOriginal = failure.marker == 73;
	}
	FLOWUI_CHECK(caughtOriginal);
	FLOWUI_CHECK(invocations == 1);
	FLOWUI_CHECK(ThrowingResult::destructions == 1);
	FLOWUI_CHECK(store.manager().appActions().isBound(call));
}

void testStorageFailureRollsBack(FlowUi::test::HeadlessVulkanFixture& vulkan) {
	ActionStore store(vulkan);
	auto& actions = store.manager().appActions();
	int value = 0;
	for (uint32_t checkpoint = 1; checkpoint <= 4; ++checkpoint) {
		store.storage().setRecordFailureCountdown(checkpoint);
		const auto failed = actions.bind(kFailure, &increment, &value);
		FLOWUI_CHECK(!failed);
		FLOWUI_CHECK(!::FlowUi::test::requireValue(actions.isBound(kFailure)));
		FLOWUI_CHECK(store.storage().resourceStats(
			FlowUi::detail::storage::ResourceKind::AppActionBinding).live == 0);
	}
	store.storage().setRecordFailureCountdown(0);
	const auto callResult = actions.bind(kFailure, &increment, &value);
	FLOWUI_CHECK(callResult);
	const auto call = callResult.value();
	FLOWUI_CHECK(actions.invoke(call) == FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(value == 1);
}

} // namespace

int main() {
	try {
		FlowUi::test::HeadlessVulkanFixture vulkan;
		std::cout << "Vulkan device: " << vulkan.deviceName() << '\n';
		FlowUi::test::Runner runner;
		runner.run("app actions bind, select, invoke, disable, and unbind", [&] {
			testBindSelectInvokeAndAvailability(vulkan);
		});
		runner.run("resource selectors retain runtime names and follow later bindings",
				   [&] { testResourceSelectorsAndRetainedCalls(vulkan); });
#if FLOW_UI_DEV_MODE
		runner.run("developer action catalogues retain authored spelling and descriptor labels",
				   [&] { testDescriptorSpellingAndDeveloperCalls(vulkan); });
#endif
#if FLOW_UI_DEV_MODE && FLOWUI_DEV_ERROR_LEVEL > 0
		runner.run("missing actions retain long spelling and reset diagnostics after mutation",
				   [&] { testOwnedMissingActionEvidence(vulkan); });
#endif
		runner.run("typed results, explicit replacement, and mismatch reporting", [&] {
			testResultsReplacementAndFailures(vulkan);
		});
		runner.run("active bindings survive reentrant unbind and exceptions", [&] {
			testReentrantUnbindAndExceptions(vulkan);
		});
		runner.run("failed result movement preserves exception and single dispatch", [&] {
			testResultTransferFailure(vulkan);
		});
		runner.run("StorageSystem publication failures roll back action records", [&] {
			testStorageFailureRollsBack(vulkan);
		});
		return runner.finish();
	} catch (const FlowUi::test::VulkanUnavailable& error) {
#ifdef FLOWUI_TEST_REQUIRE_VULKAN_DEVICE
		std::cerr << "FAIL: " << error.what() << '\n';
		return 1;
#else
		std::cout << "SKIP: " << error.what() << '\n';
		return 77;
#endif
	}
}
