#pragma once

#include "FlowUi/Public/Core/application/Flow.hpp"

#include <cstdio>
#include <cstdlib>
#include <source_location>
#include <string_view>

namespace FlowUi::test::runtime {

inline void check(bool passed, std::string_view expression,
				  std::source_location location = std::source_location::current()) {
	if (passed)
		return;
	std::fprintf(stderr, "%s:%u: %.*s\n", location.file_name(), location.line(),
				 static_cast<int>(expression.size()), expression.data());
	std::abort();
}

#define FLOWUI_RUNTIME_CHECK(expression) \
	::FlowUi::test::runtime::check(static_cast<bool>(expression), #expression)

/** Extract terminal status only after verifying the selected blocking handoff. */
[[nodiscard]] inline Status completed(const RunResult& result) noexcept {
	const auto* completion = std::get_if<RunCompleted>(&result);
	FLOWUI_RUNTIME_CHECK(completion);
	return completion->terminalStatus;
}

/** Require a rejection before admission or startup. */
[[nodiscard]] inline FlowUiError rejected(const RunResult& result) noexcept {
	const auto* rejection = std::get_if<RunRejected>(&result);
	FLOWUI_RUNTIME_CHECK(rejection && rejection->error);
	return rejection->error;
}

/** Require AppService construction through the typed element resource descriptor. */
struct ServiceResourceElement {
	struct Resources {
		explicit Resources(AppService& app) : ready(app.fonts().has_value()) {}
		bool ready;
	};
	static constexpr auto definitionId = DefinitionID("verification/runtime/service-resource");

	static void buildElement(ElementBuildContext<ServiceResourceElement>& context) {
		FLOWUI_RUNTIME_CHECK(context.resources().ready);
		Clay_ElementDeclaration rectangle{};
		rectangle.layout.sizing = {.width = CLAY_SIZING_FIXED(100),
								   .height = CLAY_SIZING_FIXED(50)};
		rectangle.backgroundColor = {32, 96, 160, 255};
		CLAY(CLAY_ID("Runtime verification rectangle"), rectangle) {}
	}
};

inline void buildFixture(AppService&, UiManager& ui) {
	ui.createElement(ServiceResourceElement{}, LocalElementName("Runtime fixture")).draw();
}

static_assert(validate_flow_element<ServiceResourceElement>());

} // namespace FlowUi::test::runtime
