#include "Fixtures.hpp"
#include "FlowUi/Public/Core/BootStrap/Flow.hpp"
#include "cases/runtime/PublicFixture.hpp"

namespace {
using namespace FlowUi;
struct alignas(64) EditorTheme {
	unsigned padding;
};
struct Palette {
	unsigned red;
};

struct Counter {
	struct Resources {
		static inline unsigned starts = 0, stops = 0;
		explicit Resources(AppService& app) : ready(app.fonts().has_value()) { ++starts; }
		~Resources() noexcept { ++stops; }
		bool ready;
	};
	struct State {
		static inline unsigned starts = 0, stops = 0;
		State() { ++starts; }
		~State() noexcept { ++stops; }
		unsigned visits = 0;
	};
	struct Parameters {
		unsigned expectedVisits = 0;
	};
	static constexpr auto definitionId = DefinitionID("verification.shared.counter");
	static constexpr auto statePolicy = ElementStatePolicy::transient(1);
	static void buildElement(ElementBuildContext<Counter>& context) {
		auto& state = context.state();
		++state.visits;
		if (!test::expect(context.resources().ready &&
							  state.visits == context.params.expectedVisits,
						  "elements.retention"))
			return;
		Clay_ElementDeclaration marker{};
		marker.layout.sizing = {CLAY_SIZING_FIXED(8), CLAY_SIZING_FIXED(8)};
		CLAY(context.clayID(), marker) {
			CLAY_TEXT(CLAY_STRING("A"), CLAY_TEXT_CONFIG({.fontId = 0, .fontSize = 10}));
		}
	}
};

struct AppBindings {
	unsigned original = 0;
	unsigned replacement = 0;

	[[nodiscard]] Status check(AppActions& actions) {
		constexpr ResourceKey key{"probe.retained"};
		const auto selected = actions.select(key);
		if (!selected)
			return unexpectedError(selected.error());
		const auto increment = [](unsigned& count) { ++count; };
		const auto bound = actions.bind(key, increment, std::ref(original));
		if (!bound)
			return unexpectedError(bound.error());
		const auto duplicate = actions.bind(key, increment, std::ref(original));
		const auto invoked = actions.invoke(*selected);
		const auto disabled = actions.setAvailability(key, {.enabled = false});
		const auto blocked = actions.invoke(*selected);
		const auto enabled = actions.setAvailability(key, {.enabled = true});
		const auto rebound = actions.rebind(key, increment, std::ref(replacement));
		const auto second = actions.invoke(*selected);
		const auto released = actions.unbind(key);
		const auto unbound = actions.invoke(*selected);
		if (!test::expect(!duplicate && duplicate.error().code == ErrorCode::ActionAlreadyBound &&
							  invoked == ActionInvocationStatus::Invoked && disabled && *disabled &&
							  blocked == ActionInvocationStatus::Disabled && enabled && *enabled &&
							  rebound && second == ActionInvocationStatus::Invoked && released &&
							  *released && unbound == ActionInvocationStatus::Unbound &&
							  original == 1 && replacement == 1,
						  "actions.retained_key_follows_rebind"))
			return unexpectedError(
				makeError(ErrorCode::InternalInvariantBroken, ErrorSite::AppInitialize));
		return {};
	}
};

[[nodiscard]] Status checkThemes(ThemeManager& themes) {
	const auto initial = themes.registerTheme<EditorTheme>("standard", {8});
	if (!initial)
		return initial;
	const auto alternate = themes.registerTheme<EditorTheme>("compact", {3}, false);
	if (!alternate)
		return alternate;
	const auto palette = themes.registerTheme<Palette>("standard", {128});
	if (!palette)
		return palette;
	const auto missing = themes.setActiveVariant<EditorTheme>("missing");
	const auto unchanged = themes.getActiveTheme<EditorTheme>();
	if (missing || missing.error().code != ErrorCode::ThemeVariantNotFound || !unchanged ||
		unchanged->get().padding != 8)
		return unexpectedError(makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::AppInitialize));
	const auto selected = themes.setActiveVariant<EditorTheme>("compact");
	if (!selected)
		return selected;
	const auto active = themes.getActiveTheme<EditorTheme>();
	const auto colors = themes.getActiveTheme<Palette>();
	if (!active || active->get().padding != 3 || !colors || colors->get().red != 128)
		return unexpectedError(makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::AppInitialize));
	return {};
}
} // namespace

int main() {
	using namespace FlowUi;
	auto font = test::makeFont();
	AppConfig config;
	config.window.width = 480;
	config.window.height = 320;
	// Public consumer cannot manually advance recording completions. Retire on the last available
	// slot.
	config.renderer.framesInFlight = 7;
	config.resources.use_build_directory = false;
	config.ui.defaultFontFamilyKey = "Independent fixture";
	config.ui.defaultFontFamily.faces = {FontFaceCreateInfo{.baked_data = font}};
	config.errors.policy.defaultFont = DefaultFontFailurePolicy::FailAppImmediately;
	unsigned frames = 0;
	AppBindings bindings;
	TextureRef texture{};
	const auto setup = [&](AppService& app) -> Status {
		const auto actions = app.actions();
		if (!actions)
			return unexpectedError(actions.error());
		const auto dispatch = bindings.check(actions->get().appActions());
		if (!dispatch)
			return dispatch;
		const auto fonts = app.fonts();
		if (!fonts)
			return unexpectedError(fonts.error());
		auto& catalog = fonts->get();
		const auto face = catalog.getFontById(0);
		if (!face || !face->defaultVariant() || face->defaultVariant()->lineHeight != 1.4f)
			return unexpectedError(makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::FontParse));
		test::rejectFont(true);
		const auto rejected = catalog.createFamily("rejected", config.ui.defaultFontFamily);
		test::rejectFont(false);
		if (rejected || catalog.getFontById(1))
			return unexpectedError(makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::FontParse));
		const auto accepted = catalog.createFamily("retry", config.ui.defaultFontFamily);
		if (!accepted)
			return unexpectedError(accepted.error());
		if (!catalog.getFontById(1))
			return unexpectedError(makeError(ErrorCode::AssetPayloadInvalid, ErrorSite::FontParse));
		const auto icons = app.icons();
		if (!icons)
			return unexpectedError(icons.error());
		const auto registered =
			icons->get().registerSvg("probe.svg", "<svg width='8' height='4'/>");
		if (!registered)
			return unexpectedError(registered.error());
		const auto icon = icons->get().textureRef("probe.svg");
		if (!icon)
			return unexpectedError(icon.error());
		texture = *icon;
		const auto rollback = test::checkIconRollback(icons->get());
		if (!rollback)
			return rollback;
		const auto themes = app.themes();
		if (!themes)
			return unexpectedError(themes.error());
		return checkThemes(themes->get());
	};
	const auto build = [&](AppService& app, UiManager& ui) -> Status {
		// The intermittent instance survives one absent frame but expires on two.
		ui.createElement(Counter{}, "persistent").setParameters({frames + 1}).draw();
		if (frames == 0 || frames == 2 || frames == 5)
			ui.createElement(Counter{}, "intermittent")
				.setParameters({frames == 2 ? 2u : 1u})
				.draw();
		CLAY(CLAY_ID("probe.icon"), {.layout = {.sizing = {.width = CLAY_SIZING_FIXED(64),
														   .height = CLAY_SIZING_FIXED(32)}},
									 .image = {.imageData = ui.imageData(texture)}}) {
			CLAY_TEXT(CLAY_STRING("AV"), CLAY_TEXT_CONFIG({.fontId = 0, .fontSize = 18}));
		}
		if (++frames >= config.renderer.framesInFlight)
			return app.requestStop();
		return {};
	};
	const auto outcome = test::runtime::completed(run(config, build, setup));
	if (!outcome) {
		const auto message = outcome.error().message();
		std::fprintf(stderr, "Provider launch failed %.*s\n", static_cast<int>(message.size()),
					 message.data());
	}
	FLOWUI_CHECK(outcome && frames == config.renderer.framesInFlight);
	FLOWUI_CHECK(Counter::Resources::starts == 1 && Counter::Resources::stops == 1);
	FLOWUI_CHECK(Counter::State::starts == 3 && Counter::State::stops == 3);
	test::verifyRetirement();
	test::checkpoint("custom_app");
	return test::finish();
}
