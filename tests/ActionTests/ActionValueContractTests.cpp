#include "TestHarness.hpp"

#include <type_traits>
#include <string>

#include <FlowUi/Public/Core/application/Flow.hpp>

namespace {

constexpr auto kSetBool = FlowUi::UiAction(
	"tests.actions.set_bool",
	[](bool& target, bool value) { target = value; });
constexpr auto kToggleBool = FlowUi::UiAction(
	"tests.actions.toggle_bool",
	[](bool& target) { target = !target; });

static_assert(!std::is_constructible_v<FlowUi::AppActionCall, FlowUi::ResourceKey>);
static_assert(!FlowUi::ActionCall::fromStable(FlowUi::ActionCallKind::App, 1, 0));
static_assert(FlowUi::ActionCall::fromStable(FlowUi::ActionCallKind::App, 1,
											 FlowUi::ResourceKeyFormatVersion));
static_assert(std::is_trivially_copyable_v<FlowUi::AppActionCall>);
static_assert(std::is_trivially_copyable_v<FlowUi::UiActionCall>);
static_assert(std::is_trivially_copyable_v<FlowUi::ActionCall>);
static_assert(std::is_empty_v<std::remove_cvref_t<decltype(kSetBool.operation)>>);
static_assert(FlowUi::FlowElement<FlowUi::Button>);
static_assert(!FlowUi::HasState<FlowUi::Button>);

template <typename Call>
concept ShortcutCanRetain = requires(
	FlowUi::ShortcutManager& shortcuts,
	FlowUi::ShortcutChord chord,
	Call call) {
	shortcuts.registerShortcut(
		chord, FlowUi::ShortcutScope::Global, 0, call,
		FlowUi::ShortcutHandling::Consume);
};

static_assert(ShortcutCanRetain<FlowUi::AppActionCall>);
static_assert(!ShortcutCanRetain<FlowUi::UiActionCall>);

void testEmptyContract() {
	const FlowUi::AppActionCall app{};
	const FlowUi::UiActionCall ui{};
	const FlowUi::ActionCall combined{};
	FLOWUI_CHECK(!app);
	FLOWUI_CHECK(!ui);
	FLOWUI_CHECK(!combined);
	FLOWUI_CHECK(combined.kind() == FlowUi::ActionCallKind::None);
}

void testUiRecipesAndTaggedDispatch() {
	FlowUi::ActionManager manager;
	bool first = false;
	bool second = false;

	const auto set = manager.uiActions().make(kSetBool, first, true);
	const auto toggle = manager.uiActions().make(kToggleBool, second);
	FLOWUI_CHECK(set);
	FLOWUI_CHECK(toggle);
	FLOWUI_CHECK(FlowUi::ActionCall{*set}.kind() == FlowUi::ActionCallKind::Ui);
	FLOWUI_CHECK(manager.availability(FlowUi::ActionCall{*set}).enabled);
	FLOWUI_CHECK(manager.invoke(FlowUi::ActionCall{*set}) ==
		FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(first);
	FLOWUI_CHECK(manager.invoke(FlowUi::ActionCall{*toggle}) ==
		FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(second);
	FLOWUI_CHECK(manager.invoke({}) == FlowUi::ActionInvocationStatus::Empty);
}

void testCheckedRecipeSelectors() {
	FlowUi::ActionManager manager;
	bool target = false;
	const auto invalid =
		FlowUi::UiAction(FlowUi::ResourceKey{}, [](bool& value) noexcept { value = true; });
	const auto rejected = manager.uiActions().make(invalid, target);
	FLOWUI_CHECK(!rejected);
	FLOWUI_CHECK(rejected.error().code == FlowUi::ErrorCode::InvalidResourceKey);
	const auto foreign =
		FlowUi::UiAction(FlowUi::ResourceKey{"toggle"}.withDomain(FlowUi::ResourceDomain::Icon),
						 [](bool& value) noexcept { value = true; });
	const auto domainMismatch = manager.uiActions().make(foreign, target);
	FLOWUI_CHECK(!domainMismatch);
	FLOWUI_CHECK(domainMismatch.error().code == FlowUi::ErrorCode::ResourceKindMismatch);
	const auto scoped = FlowUi::UiAction(FlowUi::ResourceKey{"toggle"}.inWindow(5),
										 [](bool& value) noexcept { value = true; });
	const auto windowMismatch = manager.uiActions().make(scoped, target);
	FLOWUI_CHECK(!windowMismatch);
	FLOWUI_CHECK(windowMismatch.error().code == FlowUi::ErrorCode::ResourceWindowMismatch);
	FLOWUI_CHECK(!target);
	std::string selectedName = "runtime-toggle";
	const auto runtime = FlowUi::UiAction(FlowUi::ResourceKey::fromName(selectedName),
										  [](bool& value) noexcept { value = !value; });
	const auto accepted = manager.uiActions().make(runtime, target);
	FLOWUI_CHECK(accepted);
	selectedName.assign(512, 'x');
	FLOWUI_CHECK(manager.invoke(FlowUi::ActionCall{*accepted}) ==
				 FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(target);
	const auto anonymous = manager.uiActions().make(
		FlowUi::UiAction([](bool& value) noexcept { value = false; }), target);
	FLOWUI_CHECK(anonymous);
	FLOWUI_CHECK(manager.invoke(FlowUi::ActionCall{*anonymous}) ==
				 FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(!target);
	const auto temporaryNameRecipe =
		FlowUi::UiAction(FlowUi::ResourceKey::fromName(std::string{"temporary-recipe-name"}),
						 [](bool& value) noexcept { value = true; });
#if FLOW_UI_DEV_MODE
	FLOWUI_CHECK(temporaryNameRecipe.key.debugName == "temporary-recipe-name");
#endif
	const auto temporaryNameCall = manager.uiActions().make(temporaryNameRecipe, target);
	FLOWUI_CHECK(temporaryNameCall);
	FLOWUI_CHECK(manager.invoke(FlowUi::ActionCall{*temporaryNameCall}) ==
				 FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(target);
}

void testOneButtonPropertyCoversBothActionKinds() {
	FlowUi::ActionManager manager;
	bool dropdownOpen = false;
	const auto toggle = manager.uiActions().make(kToggleBool, dropdownOpen);
	const FlowUi::ButtonParameters localButton{
		.onActivate = FlowUi::ActionCall{*toggle},
		.label = "Open menu",
	};
	const FlowUi::ButtonParameters appButton{
		.onActivate = FlowUi::ActionCall::fromStable(
			FlowUi::ActionCallKind::App, FlowUi::ResourceKey{"tests.actions.save"}.value,
			FlowUi::ResourceKeyFormatVersion),
		.label = "Save",
	};
	FLOWUI_CHECK(localButton.onActivate.kind() == FlowUi::ActionCallKind::Ui);
	FLOWUI_CHECK(appButton.onActivate.kind() == FlowUi::ActionCallKind::App);
	FLOWUI_CHECK(manager.invoke(localButton.onActivate) ==
		FlowUi::ActionInvocationStatus::Invoked);
	FLOWUI_CHECK(dropdownOpen);
	FLOWUI_CHECK(manager.invoke(appButton.onActivate) ==
		FlowUi::ActionInvocationStatus::Unbound);
	FLOWUI_CHECK(!FlowUi::ButtonParameters{}.onActivate);
}

} // namespace

int main() {
	FlowUi::test::Runner runner;
	runner.run("empty calls are trivial inert values", testEmptyContract);
	runner.run("UI recipes bind resources and tagged dispatch invokes them", testUiRecipesAndTaggedDispatch);
	runner.run("checked runtime and qualified UI recipe selectors", testCheckedRecipeSelectors);
	runner.run("one stateless Button property accepts app and local UI actions",
		testOneButtonPropertyCoversBothActionKinds);
	return runner.finish();
}
