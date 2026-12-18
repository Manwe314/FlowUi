#include "ByteContracts.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/UserInterface/FlowScopeStack.hpp"
#include "FlowUi/Private/Core/UserInterface/inputFields/InputFieldKey.hpp"
#include "FlowUi/Public/Core/BootStrap/Flow.hpp"
#include "FlowUi/Public/Core/Service/defaults/FlowUiTheme.hpp"
#include "FlowUi/Public/Core/Service/defaults/FontDefaults.hpp"
#include "FlowUi/Public/Core/Service/defaults/InputDefaults.hpp"
#include "FlowUi/Public/Core/Service/defaults/ShortcutDefaults.hpp"
#include "FlowUi/Public/Core/Service/defaults/TextureDefaults.hpp"
#include "support/Results.hpp"
#include <fstream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string_view>

namespace FlowUi::test::values {
void verifyInput();
void verifyLayout();
namespace {
constexpr auto kSetBool =
	FlowUi::UiAction("tests.actions.set_bool", [](bool& target, bool value) { target = value; });
constexpr auto kToggleBool =
	FlowUi::UiAction("tests.actions.toggle_bool", [](bool& target) { target = !target; });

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
concept ShortcutCanRetain =
	requires(FlowUi::ShortcutManager& shortcuts, FlowUi::ShortcutChord chord, Call call) {
		shortcuts.registerShortcut(chord, FlowUi::ShortcutScope::Global, 0, call,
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
	constexpr ResourceKey toggleKey{"toggle"};
	const auto foreign = FlowUi::UiAction(toggleKey.withDomain(FlowUi::ResourceDomain::Icon),
										  [](bool& value) noexcept { value = true; });
	const auto domainMismatch = manager.uiActions().make(foreign, target);
	FLOWUI_CHECK(!domainMismatch);
	FLOWUI_CHECK(domainMismatch.error().code == FlowUi::ErrorCode::ResourceKindMismatch);
	const auto scoped =
		FlowUi::UiAction(toggleKey.inWindow(5), [](bool& value) noexcept { value = true; });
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
}

void actions() {
	testEmptyContract();
	testUiRecipesAndTaggedDispatch();
	testCheckedRecipeSelectors();
	ActionManager manager;
	unsigned calls = 0;
	const auto call = requireValue(manager.uiActions().make(UiAction("test.raise",
																	 [](unsigned& count) {
																		 ++count;
																		 throw std::runtime_error(
																			 "original failure");
																	 }),
															calls));
	bool propagated = false;
	try {
		const auto status = manager.invoke(call);
		FLOWUI_CHECK(status == ActionInvocationStatus::Invoked);
	} catch (const std::runtime_error& failure) {
		propagated = std::string_view(failure.what()) == "original failure";
	}
	FLOWUI_CHECK(propagated && calls == 1);
}
namespace managerStorage = FlowUi::detail::managerStorage;
constexpr ResourceKey save{"save"};
constexpr auto staticTexture = TextureRef::fromStable(ResourceDomain::Image, "hero");
static_assert(staticTexture.sourceKey.value == ResourceKey{"hero"}.value);
static_assert(save.value == 0x096a5e18bf857c28ull);
static_assert(ResourceKey{"a"}.value == 0xaf63dc4c8601ec8cull);
static_assert(ResourceKey{"hello"}.value == 0xa430d84680aabd0bull);
static_assert(ResourceKey{""}.value == 0);
static_assert(ResourceKey{"a\0b"}.value ==
			  ResourceKey::fromName(std::string_view{"a\0b", 3}).value);
static_assert(std::is_trivially_copyable_v<ResourceKey>);
static_assert(std::is_trivially_destructible_v<ResourceKey>);
static_assert(std::is_trivially_copyable_v<TextureRef>);
static_assert(!std::is_convertible_v<std::string_view, ResourceKey>);
static_assert(!std::is_constructible_v<ResourceKey, uint64_t>);
void constructionAndScope() {
	std::string runtimeName = "save";
	FLOWUI_CHECK(ResourceKey::fromName(runtimeName).value == save.value);
	const std::array<ResourceDomain, 9> domains{
		ResourceDomain::Image,		ResourceDomain::Icon,	  ResourceDomain::Font,
		ResourceDomain::AppAction,	ResourceDomain::UiAction, ResourceDomain::Shortcut,
		ResourceDomain::InputField, ResourceDomain::Theme,	  ResourceDomain::Viewport};
	for (const auto domain : domains) {
		const auto qualified = save.withDomain(domain).inWindow(42);
		FLOWUI_CHECK(qualified.value == save.value);
		const auto normalized = managerStorage::normalizeResourceKey(
			save, domain, managerStorage::ResourceScope::WindowLocal, 42);
		FLOWUI_CHECK(normalized && normalized->name == save.value && normalized->window == 42);
		FLOWUI_CHECK(!managerStorage::normalizeResourceKey(
			qualified, domain, managerStorage::ResourceScope::AppShared));
		FLOWUI_CHECK(!managerStorage::normalizeResourceKey(
			qualified, domain, managerStorage::ResourceScope::WindowLocal, 43));
	}
	FLOWUI_CHECK(!managerStorage::normalizeResourceKey({}, ResourceDomain::Image,
													   managerStorage::ResourceScope::AppShared));
	FLOWUI_CHECK(!managerStorage::normalizeResourceKey(save.withDomain(ResourceDomain::Icon),
													   ResourceDomain::Image,
													   managerStorage::ResourceScope::AppShared));
	FLOWUI_CHECK(!ResourceKey::fromValue(save.value, 0));
	FLOWUI_CHECK(ResourceKey::fromValue(save.value, ResourceKeyFormatVersion).value == save.value);
	const char highBytes[]{static_cast<char>(0xff), static_cast<char>(0x80)};
	FLOWUI_CHECK(ResourceKey::fromName(std::string_view{highBytes, 2}).value ==
				 0x0a9a2607b6f6e56aull);
}
template <typename ID>
concept AcceptsCompleteFieldSurface =
	requires(FlowUi::InputFieldManager& manager, ID id, const FlowUi::FieldRequest& request,
			 std::string_view text) {
		{ manager.requestField(id, request) } -> std::same_as<FlowUi::FieldQueryResult>;
		{ manager.requestCaret(id, FlowUi::CaretRequestKind::SetPrimary) } -> std::same_as<void>;
		{ manager.removeField(id) } -> std::same_as<bool>;
		{ manager.replaceText(id, text) } -> std::same_as<bool>;
		{
			manager.applyEdits(id, std::span<const FlowUi::TextReplacement>{},
							   FlowUi::EditOrigin::Programmatic)
		} -> std::same_as<FlowUi::EditResult>;
	};

static_assert(AcceptsCompleteFieldSurface<FlowUi::FlowElementID>);
static_assert(AcceptsCompleteFieldSurface<FlowUi::GlobalFlowID>);
static_assert(AcceptsCompleteFieldSurface<FlowUi::FlowElementPartID>);
static_assert(AcceptsCompleteFieldSurface<FlowUi::ResourceKey>);
static_assert(!AcceptsCompleteFieldSurface<FlowUi::FlowDefinitionID>);
static_assert(!AcceptsCompleteFieldSurface<FlowUi::FlowElementPart>);
static_assert(!AcceptsCompleteFieldSurface<uint64_t>);
static_assert(!AcceptsCompleteFieldSurface<std::string_view>);
void identity() {
	constructionAndScope();
	using namespace FlowUi::detail::input_field;
	constexpr FlowElementID local{.value = 42};
	constexpr GlobalFlowID global{.value = 42};
	constexpr FlowElementPartID part{.value = 42};
	static_assert(toInputFieldKey(local) == toInputFieldKey(global));
	static_assert(toInputFieldKey(global) == toInputFieldKey(part));
	static_assert(toInputFieldKey(part) != resourceInputFieldKey(42));
	auto rows = IndexedIDs("channel", 3);
	const auto first = rows.next();
	const auto second = rows.next();
	FLOWUI_CHECK(first == Indexed("channel", 3) && second == Keyed("channel", 4));
	FLOWUI_CHECK(RuntimeName("save").token == LocalElementName("save").token);
	detail::manager_storage::FlowScopeStack scopes;
	scopes.reserve(3);
	scopes.beginFrame();
	const auto parent = scopes.push(local);
	const auto child = scopes.push(FlowElementID{.value = 43});
	FLOWUI_CHECK(scopes.depth() == 3 && scopes.current().value == 43);
	scopes.restore(child);
	FLOWUI_CHECK(scopes.current() == local);
	scopes.restore(parent);
	bool rejected = false;
	try {
		const auto prior = scopes.push(InvalidFlowElementID);
		scopes.restore(prior);
	} catch (const FlowUiException& failure) {
		rejected = failure.error().code == ErrorCode::InvalidElementId &&
				   failure.error().site == ErrorSite::UiManagerOpenElement;
	}
	FLOWUI_CHECK(rejected && scopes.current() == RootFlowScopeID && scopes.depth() == 1);
	scopes.cancelFrame();
	FLOWUI_CHECK(scopes.depth() == 0);

	InteractionSnapshot snapshot;
	snapshot.pressedElementIds.emplace_back(FlowIDToClayID(global));
	FLOWUI_CHECK(snapshot.isPressed(global) && !snapshot.isHeld(global));
}
void checkPlatformShortcuts(PlatformShortcutStyle platform) {
	DefaultTextShortcutConfig configuration{};
	configuration.platform = platform;
	const auto plan = defaults::text_shortcuts(configuration);
	FLOWUI_CHECK(plan);
	FLOWUI_CHECK(plan->binding_count == 14u);
	const auto bindings = std::span{plan->bindings}.first(plan->binding_count);
	FLOWUI_CHECK(bindings.front().command == TextCommand::SelectAll);
	FLOWUI_CHECK(bindings.front().chord.key == keyCode(Key::A));
	for (const auto& binding : bindings) {
		const auto& chord = binding.chord;
		FLOWUI_CHECK(chord.trigger == ShortcutTrigger::Press);
		FLOWUI_CHECK(chord.key != keyCode(Key::Z) && chord.key != keyCode(Key::Y));
		const bool wordCommand = binding.command == TextCommand::MoveWordLeft ||
								 binding.command == TextCommand::MoveWordRight ||
								 binding.command == TextCommand::DeleteWordBackward ||
								 binding.command == TextCommand::DeleteWordForward;
		if (platform == PlatformShortcutStyle::Control) {
			FLOWUI_CHECK(chord.ctrl && !chord.super && !chord.alt);
		} else {
			FLOWUI_CHECK(!chord.ctrl);
			FLOWUI_CHECK(chord.alt == wordCommand);
			FLOWUI_CHECK(chord.super != wordCommand);
		}
		if (binding.command == TextCommand::MoveDocumentStart)
			FLOWUI_CHECK(chord.key == (platform == PlatformShortcutStyle::Control
										   ? keyCode(Key::Home)
										   : keyCode(Key::Left)));
		if (binding.command == TextCommand::MoveDocumentEnd)
			FLOWUI_CHECK(chord.key == (platform == PlatformShortcutStyle::Control
										   ? keyCode(Key::End)
										   : keyCode(Key::Right)));
	}
	for (size_t first = 0u; first < bindings.size(); ++first) {
		for (size_t second = first + 1u; second < bindings.size(); ++second) {
			const auto& first_chord = bindings[first].chord;
			const auto& second_chord = bindings[second].chord;
			FLOWUI_CHECK(
				first_chord.key != second_chord.key || first_chord.ctrl != second_chord.ctrl ||
				first_chord.shift != second_chord.shift || first_chord.alt != second_chord.alt ||
				first_chord.super != second_chord.super);
		}
	}
}

void checkCommandFamilies() {
	DefaultTextShortcutConfig configuration{};
	configuration.clipboard = false;
	configuration.wordNavigation = false;
	const auto selection = defaults::text_shortcuts(configuration);
	FLOWUI_CHECK(selection && selection->binding_count == 1u);
	FLOWUI_CHECK(selection->bindings[0].command == TextCommand::SelectAll);
	configuration.selectAll = false;
	configuration.clipboard = true;
	const auto clipboard = defaults::text_shortcuts(configuration);
	FLOWUI_CHECK(clipboard && clipboard->binding_count == 3u);
	FLOWUI_CHECK(clipboard->bindings[0].command == TextCommand::Copy);
	FLOWUI_CHECK(clipboard->bindings[1].command == TextCommand::Cut);
	FLOWUI_CHECK(clipboard->bindings[2].command == TextCommand::Paste);
	configuration.clipboard = false;
	configuration.wordNavigation = true;
	const auto navigation = defaults::text_shortcuts(configuration);
	FLOWUI_CHECK(navigation && navigation->binding_count == 10u);
	configuration.wordNavigation = false;
	const auto empty = defaults::text_shortcuts(configuration);
	FLOWUI_CHECK(empty && empty->binding_count == 0u);
}

void checkDisabledAndInvalidConfiguration() {
	DefaultTextShortcutConfig configuration{};
	configuration.platform = static_cast<PlatformShortcutStyle>(255u);
	const auto invalid = defaults::text_shortcuts(configuration);
	FLOWUI_CHECK(!invalid);
	FLOWUI_CHECK(invalid.error().code == ErrorCode::ShortcutInvalid);
	FLOWUI_CHECK(invalid.error().site == ErrorSite::ShortcutManagerInitialize);
	configuration.enabled = false;
	const auto disabled = defaults::text_shortcuts(configuration);
	FLOWUI_CHECK(disabled && disabled->binding_count == 0u);
}

void checkAutomaticPlatform() {
	const auto automatic = defaults::text_shortcuts(DefaultTextShortcutConfig{});
	FLOWUI_CHECK(automatic && automatic->binding_count == 14u);
#if defined(__APPLE__)
	FLOWUI_CHECK(automatic->bindings[0].chord.super);
	FLOWUI_CHECK(!automatic->bindings[0].chord.ctrl);
#else
	FLOWUI_CHECK(automatic->bindings[0].chord.ctrl);
	FLOWUI_CHECK(!automatic->bindings[0].chord.super);
#endif
}
void testMissingTexturePixels() {
	const auto texture = FlowUi::defaults::missing_texture();
	FLOWUI_CHECK(texture.width == 2);
	FLOWUI_CHECK(texture.height == 2);
	FLOWUI_CHECK(texture.bytes.size() == 16);

	constexpr std::array<std::byte, 4> purple{std::byte{128}, std::byte{0}, std::byte{255},
											  std::byte{255}};
	constexpr std::array<std::byte, 4> cyan{std::byte{0}, std::byte{255}, std::byte{255},
											std::byte{255}};
	FLOWUI_CHECK(std::ranges::equal(texture.bytes.subspan(0, 4), purple));
	FLOWUI_CHECK(std::ranges::equal(texture.bytes.subspan(4, 4), cyan));
	FLOWUI_CHECK(std::ranges::equal(texture.bytes.subspan(8, 4), cyan));
	FLOWUI_CHECK(std::ranges::equal(texture.bytes.subspan(12, 4), purple));
	FLOWUI_CHECK(FlowUi::defaults::missing_texture().bytes.data() == texture.bytes.data());
}

void testThemePresets() {
	const auto dark = FlowUi::FlowUiTheme::dark();
	const auto light = FlowUi::FlowUiTheme::light();
	FLOWUI_CHECK(dark.background.r == 30.0f / 255.0f);
	FLOWUI_CHECK(dark.textPrimary.r == 1.0f);
	FLOWUI_CHECK(light.background.r == 1.0f);
	FLOWUI_CHECK(light.background.a == 1.0f);
	FLOWUI_CHECK(light.textPrimary.r == 0.0f);
	FLOWUI_CHECK(light.textPrimary.a == 1.0f);
	FLOWUI_CHECK(light.border.r == 204.0f / 255.0f);
	FLOWUI_CHECK(light.primary.r == dark.primary.r);
	FLOWUI_CHECK(light.primary.g == dark.primary.g);
	FLOWUI_CHECK(light.defaultFontFamily == dark.defaultFontFamily);
	FLOWUI_CHECK(light.spacingMd == dark.spacingMd);
}

void testInputOverlayDefaultsFollowConfiguration() {
	FlowUi::InputManagerConfig config{};
	config.caretWidthPx = 3.0f;
	config.caretHeightOverflowTopPx = 4.0f;
	config.caretHeightOverflowBottomPx = 5.0f;
	config.caretColor = {1.0f, 2.0f, 3.0f, 4.0f};
	config.highlightBoxColor = {5.0f, 6.0f, 7.0f, 8.0f};
	config.highlightedTextColor = {9.0f, 10.0f, 11.0f, 12.0f};

	const auto style = FlowUi::defaults::input_field_overlay_style(config);
	FLOWUI_CHECK(style.caretShape == FlowUi::InputCaretShape::Bar);
	FLOWUI_CHECK(style.caretThicknessPx == 3.0f);
	FLOWUI_CHECK(style.caretBlockWidthPx == 8.0f);
	FLOWUI_CHECK(style.caretHeightOverflowTopPx == 4.0f);
	FLOWUI_CHECK(style.caretHeightOverflowBottomPx == 5.0f);
	FLOWUI_CHECK(style.caretColor.r == config.caretColor.r);
	FLOWUI_CHECK(style.caretColor.a == config.caretColor.a);
	FLOWUI_CHECK(style.selectionBoxColor.g == config.highlightBoxColor.g);
	FLOWUI_CHECK(style.selectionBoxColor.a == config.highlightBoxColor.a);
	FLOWUI_CHECK(style.selectedTextColor.b == config.highlightedTextColor.b);
	FLOWUI_CHECK(style.selectedTextColor.a == config.highlightedTextColor.a);
	FLOWUI_CHECK(style.caretBlinkPeriodSeconds == 1.0);
	FLOWUI_CHECK(style.caretBlinkVisibleSeconds == 0.5);

	config.caretWidthPx = 12.0f;
	FLOWUI_CHECK(FlowUi::defaults::input_field_overlay_style(config).caretBlockWidthPx == 12.0f);
}

void verifyDefaults() {
	checkPlatformShortcuts(PlatformShortcutStyle::Control);
	checkPlatformShortcuts(PlatformShortcutStyle::Command);
	checkAutomaticPlatform();
	checkCommandFamilies();
	checkDisabledAndInvalidConfiguration();
	testMissingTexturePixels();
	testThemePresets();
	testInputOverlayDefaultsFollowConfiguration();
	const auto face = requireValue(defaults::missing_font());
	FLOWUI_CHECK(face.path.empty() && !face.baked_data.empty());
	FLOWUI_CHECK(face.baked_data.data() ==
				 requireValue(defaults::missing_font()).baked_data.data());
	const ShortcutManagerConfig shortcuts{};
	FLOWUI_CHECK(!shortcuts.window.enabled && shortcuts.window.close_window.enabled);
	FLOWUI_CHECK(!shortcuts.window.close_window.chord);
}

void errors() {
	static_assert(noexcept(path_from_utf8(std::declval<std::string_view>())));
	const auto original = makeError(ErrorCode::PlatformSurfaceCreationFailed,
									ErrorSite::WindowSurfaceCreate, 42, 77, 123);
	const auto preserved = detail::catchResult<Status>(
		ErrorSite::AppInitialize, [&]() -> Status { throw FlowUiException(original); });
	FLOWUI_CHECK(!preserved);
	FLOWUI_CHECK(sameError(preserved.error(), original));
	FLOWUI_CHECK(preserved.error().nativeCode == original.nativeCode);
	const auto allocation = detail::catchResult<Result<int>>(
		ErrorSite::ResourceReadFile, []() -> Result<int> { throw std::bad_alloc{}; });
	FLOWUI_CHECK(!allocation);
	FLOWUI_CHECK(sameError(allocation.error(),
						   makeError(ErrorCode::AllocationFailed, ErrorSite::ResourceReadFile)));
	constexpr ResourceKey toggleKey{"toggle"};
	const auto foreign = detail::catchResult<Status>(
		ErrorSite::AppInitialize, []() -> Status { throw std::runtime_error("callback failure"); });
	FLOWUI_CHECK(!foreign);
	FLOWUI_CHECK(sameError(
		foreign.error(), makeError(ErrorCode::ForeignExceptionObserved, ErrorSite::AppInitialize)));
	PopupManager popups;
	const auto popup = popups.request(FlowElementID{.value = 1}, PopupRequest{});
	FLOWUI_CHECK(!popup && popup.error().code == ErrorCode::ObjectNotInitialized &&
				 popup.error().site == ErrorSite::PopupRequest);
	ThemeManager themes;
	const auto theme = themes.getActiveTheme<FlowUiTheme>();
	FLOWUI_CHECK(!theme && theme.error().code == ErrorCode::ObjectNotInitialized);
	FontManager fonts;
	const auto atlas = fonts.getAtlasResource();
	FLOWUI_CHECK(!atlas && atlas.error().code == ErrorCode::ObjectNotInitialized);
	FLOWUI_CHECK(atlas.error().site == ErrorSite::FontLookupFamily);
}

namespace text = detail::text;

void testStorageStrategiesAndViews() {
	text::FieldStorage single = text::makeFieldStorage(TextFieldMode::SingleLine, "small");
	FLOWUI_CHECK(text::storageMode(single) == TextFieldMode::SingleLine);
	FLOWUI_CHECK(text::contiguous(single).value_or("") == "small");
	FLOWUI_CHECK(text::lineCount(single) == 1u);

	std::string document;
	document.reserve(220000);
	for (size_t i = 0; i < 20000; ++i)
		document += "line value\n";
	text::FieldStorage multiline = text::makeFieldStorage(TextFieldMode::MultiLine, document);
	FLOWUI_CHECK(text::storageMode(multiline) == TextFieldMode::MultiLine);
	FLOWUI_CHECK(!text::contiguous(multiline).has_value());
	FLOWUI_CHECK(std::get<text::MultiLineStorage>(multiline).chunks.size() > 1u);
	FLOWUI_CHECK(text::lineCount(multiline) == 20001u);
	FLOWUI_CHECK(text::lineRange(multiline, 10000u).endByte -
					 text::lineRange(multiline, 10000u).startByte ==
				 10u);

	const TextRange visibleRange = text::lineRange(multiline, 10000u);
	size_t visitedBytes = 0;
	text::forEachChunk(multiline, visibleRange,
					   [&](std::string_view chunk) { visitedBytes += chunk.size(); });
	FLOWUI_CHECK(visitedBytes == 10u);
	FLOWUI_CHECK(text::copy(multiline, visibleRange) == "line value");

	const size_t lineCountBefore = text::lineCount(multiline);
	text::replace(multiline, visibleRange, "first\nsecond");
	FLOWUI_CHECK(!text::contiguous(multiline).has_value());
	FLOWUI_CHECK(text::lineCount(multiline) == lineCountBefore + 1u);
	FLOWUI_CHECK(text::copy(multiline, text::lineRange(multiline, 10000u)) == "first");
	FLOWUI_CHECK(text::copy(multiline, text::lineRange(multiline, 10001u)) == "second");
	FLOWUI_CHECK(!text::migrate(multiline, TextFieldMode::SingleLine));
}

void testUtf8AndCrossChunkEdits() {
	std::string document(text::MultiLineStorage::TargetChunkBytes - 1u, 'a');
	document += "é\nlast";
	text::FieldStorage storage = text::makeFieldStorage(TextFieldMode::MultiLine, document);
	const size_t codepoint = text::MultiLineStorage::TargetChunkBytes - 1u;
	FLOWUI_CHECK(text::nextUtf8Codepoint(storage, codepoint) == codepoint + 2u);
	FLOWUI_CHECK(text::previousUtf8Codepoint(storage, codepoint + 2u) == codepoint);
	FLOWUI_CHECK(text::clampUtf8Boundary(storage, codepoint + 1u) == codepoint);

	text::replace(storage, TextRange{codepoint, codepoint + 3u}, "x\ny\n");
	FLOWUI_CHECK(text::lineCount(storage) == 3u);
	FLOWUI_CHECK(text::copy(storage, text::lineRange(storage, 1u)) == "y");
	FLOWUI_CHECK(text::copy(storage, text::lineRange(storage, 2u)) == "last");
}
static_assert(!noexcept(std::declval<AppActions&>().invoke(AppActionCall{})));
static_assert(!noexcept(std::declval<AppActions&>().invokeFor<int>(AppActionCall{})));
static_assert(!noexcept(std::declval<ActionManager&>().invoke(ActionCall{})));
static_assert(noexcept(std::declval<PopupManager&>().request(FlowElementID{}, PopupRequest{})));
static_assert(!noexcept(std::declval<PopupManager&>().dismiss(FlowElementID{})));
static_assert(noexcept(std::declval<ShortcutManager&>().unregisterShortcut(0)));
static_assert(!noexcept(std::declval<InputFieldManager&>().requestField(FlowElementID{},
																		FieldRequest{})));
static_assert(!noexcept(std::declval<InputFieldManager&>().replaceText(FlowElementID{},
																	   std::string_view{})));
static_assert(!noexcept(std::declval<UiManager&>().toClayString(std::string_view{})));
static_assert(std::same_as<decltype(std::declval<ActionManager&>().invoke(ActionCall{})),
						   ActionInvocationStatus>);
static_assert(std::same_as<decltype(std::declval<InputFieldManager&>().requestField(
							   FlowElementID{}, FieldRequest{})),
						   FieldQueryResult>);
static_assert(std::same_as<decltype(std::declval<InputFieldManager&>().requestCaret(
							   FlowElementID{}, CaretRequestKind::ClearAll)),
						   void>);
static_assert(std::same_as<decltype(std::declval<InputFieldManager&>().applyEdits(
							   FlowElementID{}, std::span<const TextReplacement>{})),
						   EditResult>);
static_assert(
	std::same_as<decltype(std::declval<PopupManager&>().consumeDismissed(FlowElementID{})), bool>);

void storage() {
	event("storage.multiline");
	testStorageStrategiesAndViews();
	event("storage.utf8");
	testUtf8AndCrossChunkEdits();
	verifyLayout();
}

#if FLOWUI_CONFIG_FSELI
void numeric() {
	using namespace FSEL::detail::numeric_text;
	using namespace std::string_view_literals;
	for (const auto draft : {""sv, "-"sv, "."sv, "1e"sv, "1e-"sv, "1e+"sv}) {
		event(draft.empty() ? "empty-number"sv : draft);
		FLOWUI_CHECK(parse<double>(draft).status == ParseStatus::Incomplete);
	}
	for (const auto invalid : {"12px"sv, "nan"sv, "1.2.3"sv, "1\0"sv}) {
		FLOWUI_CHECK(parse<double>(invalid).status == ParseStatus::Invalid);
	}
	const auto complete = parse<double>("-12.5");
	FLOWUI_CHECK(complete.status == ParseStatus::Complete && complete.value == -12.5);
	for (const auto boundary : {"-9223372036854775809"sv, "9223372036854775808"sv}) {
		event(boundary);
		FLOWUI_CHECK(parse<std::int64_t>(boundary).status == ParseStatus::Overflow);
	}
	FLOWUI_CHECK(parse<std::uint64_t>("18446744073709551616").status == ParseStatus::Overflow);
	const auto minimum = parse<std::int64_t>("-9223372036854775808");
	const auto maximum = parse<std::int64_t>("9223372036854775807");
	const auto unsignedMax = parse<std::uint64_t>("18446744073709551615");
	FLOWUI_CHECK(minimum.status == ParseStatus::Complete &&
				 minimum.value == std::numeric_limits<std::int64_t>::min());
	FLOWUI_CHECK(maximum.status == ParseStatus::Complete &&
				 maximum.value == std::numeric_limits<std::int64_t>::max());
	FLOWUI_CHECK(unsignedMax.status == ParseStatus::Complete &&
				 unsignedMax.value == std::numeric_limits<std::uint64_t>::max());
	FLOWUI_CHECK(format(unsignedMax.value).view() == "18446744073709551615");
	namespace math = FSEL::detail::numeric;
	const math::Bounds<int> bounds{.lower = -10, .upper = 10};
	FLOWUI_CHECK(math::stepValue(9, 4, 1, bounds) == 10);
	FLOWUI_CHECK(math::stepValue(-9, 4, -1, bounds) == -10);
	FLOWUI_CHECK(math::offsetBySteps(0, 2, -3, bounds) == -6);
	FLOWUI_CHECK(!math::resolveBounds<int>(10, -10).valid);
	namespace drag = FSEL::detail::drag_value;
	FLOWUI_CHECK(!drag::crossedThreshold(3.9f, 4.0f));
	FLOWUI_CHECK(drag::crossedThreshold(-4.f, 4.0f));
	FLOWUI_CHECK(drag::stepCountForDelta(-15.9f, 4.0f) == -3);
	FLOWUI_CHECK(drag::stepCountForDelta(10.0f, 0.0f) == 0);
	namespace slider = FSEL::detail::slider;
	const auto inverted = slider::normalizeBounds(10.0, -10.0);
	FLOWUI_CHECK(slider::normalizedRatio(0.0, inverted) == 0.5);
	FLOWUI_CHECK(slider::valueFromRatio(2.0, inverted) == 10.0);
	FLOWUI_CHECK(slider::valueFromRatio(-1.0, inverted) == -10.0);
	FLOWUI_CHECK(slider::snapValue(-0.8, {-1.0, 1.0}, 0.25) == -0.75);
}
#endif

[[nodiscard]] std::string loadSeed(const std::filesystem::path& path) {
	std::ifstream stream(path, std::ios::binary);
	FLOWUI_CHECK(stream && std::filesystem::file_size(path) <= byteLimit);
	std::string bytes{std::istreambuf_iterator<char>(stream), {}};
	FLOWUI_CHECK(!stream.bad());
	return bytes;
}

void replayCorpus() {
	using namespace std::string_view_literals;
	for (const auto input : {""sv, ".\0."sv, "\x80"sv, "\xf0\x80\x80"sv})
		FLOWUI_CHECK(verifyBytes(input));
	std::vector<std::filesystem::path> seeds;
	for (const auto& file : std::filesystem::directory_iterator(FLOWUI_VALUE_CORPUS))
		if (file.is_regular_file())
			seeds.emplace_back(file.path());
	FLOWUI_CHECK(!seeds.empty());
	std::ranges::sort(seeds);
	for (const auto& path : seeds) {
		event(path.filename().string());
		const auto bytes = loadSeed(path);
		FLOWUI_CHECK(verifyBytes(bytes));
	}
}

#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
void verifySchema() {
	using namespace devSystems::agentic;
	const auto directory = std::filesystem::path(FLOWUI_VALUE_CORPUS);
	const auto duplicate = parse_json(loadSeed(directory / "duplicate-key"));
	FLOWUI_CHECK(!duplicate);
	auto valid = requireValue(parse_json(loadSeed(directory / "plan.json")));
	auto plan = requireValue(interaction_plan_from_json(valid));
	const auto compiled = requireValue(compile_interaction_plan(plan));
	FLOWUI_CHECK(compiled.frame_count == 3);
	valid.set("unrecognized", Json{});
	FLOWUI_CHECK(!interaction_plan_from_json(valid));
	FLOWUI_CHECK(!parse_json(std::string(80, '[')));
}
#endif

struct Case {
	std::string_view name;
	void (*execute)();
};
constexpr Case cases[] = {
	{"actions", actions},	  {"defaults", verifyDefaults}, {"errors", errors},
	{"identity", identity},	  {"input", verifyInput},		{"storage", storage},
	{"corpus", replayCorpus},
#if FLOWUI_CONFIG_FSELI
	{"numeric", numeric},
#endif
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
	{"schema", verifySchema},
#endif
};
} // namespace
} // namespace FlowUi::test::values

int main(int argc, char** argv) {
	using namespace FlowUi::test;
	if (argc != 2)
		return EXIT_FAILURE;
	for (const auto& selected : values::cases) {
		if (selected.name != argv[1])
			continue;
		selected.execute();
		checkpoint(std::string("values.") + std::string(selected.name));
		return finish();
	}
	std::fprintf(stderr, "Unknown portable case %s\n", argv[1]);
	return EXIT_FAILURE;
}
