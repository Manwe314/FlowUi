#include <cstdint>
#include <iostream>
#include <string>
#include <string_view>

#include <FSEL/Button.hpp>
#include <FSEL/TextInput.hpp>
#include <FlowUi/Public/Core/BootStrap/Flow.hpp>
#include <FlowUi/Public/Core/Service/graphics/Color.hpp>

namespace {

[[nodiscard]] bool checkStatus(const FlowUi::Status& status) {
	if (status)
		return true;
	std::cerr << "FlowUi example failed: " << FlowUi::errorName(status.error().code) << '\n';
	return false;
}

struct DemoState {
	std::string text = "Hello from the main window";
	std::string status = "Type some text, then open a window.";
	uint64_t nextWindowNumber = 1;
	bool createWindowRequested = false;
};

inline constexpr auto request_text_window = FlowUi::UiAction(
	"example.open-text-window", [](DemoState& state) { state.createWindowRequested = true; });

Clay_TextElementConfig textStyle(
	uint16_t size,
	Clay_Color color = FlowUi::Flow_Color("#e8edf7ff")) {
	Clay_TextElementConfig style{};
	style.textColor = color;
	style.fontSize = size;
	style.wrapMode = CLAY_TEXT_WRAP_WORDS;
	style.textAlignment = CLAY_TEXT_ALIGN_LEFT;
	style.fontId = 0;
	return style;
}

Clay_ElementDeclaration pageStyle() {
	Clay_ElementDeclaration page{};
	page.layout.sizing = {
		.width = CLAY_SIZING_GROW(0),
		.height = CLAY_SIZING_GROW(0),
	};
	page.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
	page.layout.padding = CLAY_PADDING_ALL(24);
	page.layout.childGap = 16;
	page.backgroundColor = FlowUi::Flow_Color("#171b24ff");
	return page;
}

template <FlowUi::FlowElement Element>
void drawElement(FlowUi::UiManager& ui, const Element& element,
				 FlowUi::LocalElementName name, FlowUi::ParametersOf<Element> parameters) {
	ui.createElement(element, name).setParameters(std::move(parameters)).draw();
}

void drawMainWindow(FlowUi::UiManager& ui, DemoState& state) {
	const auto& actions = ui.actions();
	const Clay_TextElementConfig heading = textStyle(24);
	const Clay_TextElementConfig helper = textStyle(14, FlowUi::Flow_Color("#aeb8ccff"));

	const auto pageId = ui.toClaySID("example/main/page");
	const auto headingText = ui.toClayString("Multi-window text demo");
	const auto statusText = ui.toClayString(state.status);
	CLAY(pageId, pageStyle()) {
		CLAY_TEXT(headingText, CLAY_TEXT_CONFIG(heading));

		drawElement(ui, FlowUi::FSEL::kTextInput, "example/main/text-input", FlowUi::FSEL::TextInputParameters{
				.value = &state.text,
				.maxBytes = 4096,
				.idleOverrides = {.backgroundColor = FlowUi::Flow_Color("#f3f5f8ff")},
				.sizing =
					Clay_Sizing{
						.width = CLAY_SIZING_GROW(0),
						.height = CLAY_SIZING_FIT(0),
					},
			});

		drawElement(ui, FlowUi::FSEL::kButton, "example/main/open-window", FlowUi::FSEL::ButtonParameters{
				.onActivate =
					FlowUi::ActionCall{FlowUi::ValueOrThrow(
							actions.uiActions().make(request_text_window, state))},
				.text = "Open text window",
				.idleOverrides =
					{
						.backgroundColor = FlowUi::Flow_Color("#78a9ffff"),
						.labelColor = FlowUi::Flow_Color("#101522ff"),
						.borderColor = FlowUi::Flow_Color("#a9c7ffff"),
					},
				.contentMode = FlowUi::FSEL::ButtonContentMode::TextOnly,
			});

		CLAY_TEXT(statusText, CLAY_TEXT_CONFIG(helper));
	}
}

void drawTextWindow(FlowUi::UiManager& ui, const DemoState& state) {
	const Clay_TextElementConfig heading = textStyle(18, FlowUi::Flow_Color("#aeb8ccff"));
	const Clay_TextElementConfig content = textStyle(28);
	const std::string_view visibleText = state.text.empty()
		? std::string_view("(the input is empty)")
		: std::string_view(state.text);

	const auto pageId = ui.toClaySID("example/text-window/page");
	const auto headingText = ui.toClayString("Text from the main window:");
	const auto bodyText = ui.toClayString(visibleText);
	CLAY(pageId, pageStyle()) {
		CLAY_TEXT(headingText, CLAY_TEXT_CONFIG(heading));
		CLAY_TEXT(bodyText, CLAY_TEXT_CONFIG(content));
	}
}

[[nodiscard]] FlowUi::Result<FlowUi::WindowId> requestTextWindow(
	FlowUi::AppService& app, DemoState& state, bool& secondaryBuilt) {
	state.createWindowRequested = false;

	FlowUi::WindowConfig config{};
	config.width = 560;
	config.height = 260;
	config.title = "FlowUi text window " + std::to_string(state.nextWindowNumber++);

	return app.requestWindow(config,
		[&state, &secondaryBuilt, title = config.title, opened = false](
			FlowUi::AppService&, FlowUi::UiManager& ui) mutable {
			drawTextWindow(ui, state);
			if (!opened) {
				state.status = "Opened " + title + ".";
				opened = true;
			}
			secondaryBuilt = true;
		});
}

} // namespace

int main(int argumentCount, char** arguments) {
	const bool smoke = argumentCount == 2 && std::string_view(arguments[1]) == "--smoke";
	if (argumentCount != 1 && !smoke) {
		std::cerr << "Usage: flowui_multi_window_example [--smoke]\n";
		return 2;
	}

	FlowUi::AppConfig config{};
	config.window.title = "FlowUi multi-window example";
	config.window.width = 680;
	config.window.height = 360;
	config.ui.fontAtlasSize = 1024;

	// The example host runs one application. Keep shared window state for its lifetime.
	static DemoState state{};
	state.createWindowRequested = smoke;
	static FlowUi::WindowId smokeWindow = FlowUi::InvalidWindowId;
	static std::uint32_t smokeMainFrames = 0;
	static bool secondaryBuilt = false;
	static bool smokeCompleted = false;

	const auto result = FlowUi::run(
		config, [smoke](FlowUi::AppService& app, FlowUi::UiManager& ui) -> FlowUi::Status {
			if (smoke && ++smokeMainFrames > 1 && secondaryBuilt && app.hasWindow(smokeWindow)) {
				smokeCompleted = true;
				return app.requestStop();
			}
			if (smoke && smokeMainFrames >= 120)
				return app.requestStop();

			drawMainWindow(ui, state);
			if (!state.createWindowRequested)
				return {};
			const auto requested = requestTextWindow(app, state, secondaryBuilt);
			if (!requested) {
				if (smoke)
					return FlowUi::unexpectedError(requested.error());
				state.status = std::string("Could not create the window: ") +
					std::string(FlowUi::errorName(requested.error().code));
			} else if (smoke) {
				smokeWindow = *requested;
			}
			return {};
		});
	if (const auto* rejected = std::get_if<FlowUi::RunRejected>(&result)) {
		std::cerr << "FlowUi example rejected: " << FlowUi::errorName(rejected->error.code) << '\n';
		return 1;
	}
	if (std::holds_alternative<FlowUi::RunAccepted>(result))
		return 0; // A callback host keeps its event loop alive and checks smoke after retirement.
	if (!checkStatus(std::get<FlowUi::RunCompleted>(result).terminalStatus))
		return 1;
	if (smoke) {
		if (!smokeCompleted) {
			std::cerr << "FlowUi example smoke ended before both managed builders ran\n";
			return 1;
		}
		std::cout << "FlowUi example smoke passed: both managed builders ran and the secondary window committed\n";
	}
	return 0;
}
