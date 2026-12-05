#pragma once

#include "FlowUi/Public/Core/application/Flow.hpp"
#include "TestHarness.hpp"
#include "recording/RecordingRendererService.hpp"

#include <string>

namespace FlowUi::test::recording_resources {

/** Exercise named editing state and frame handles through actual CPU-host frames. */
inline void verifyNamedInputFieldResources(App& app, const uint32_t& missingEvents) {
	const WindowId mainWindow = app.mainWindowId();
	const WindowId secondWindow =
		test::requireValue(app.createWindow(WindowConfigOverrides{.width = 240, .height = 160}));
	constexpr ResourceKey search{"recording.named.search"};
	struct FieldSnapshot {
		std::string text{};
		FieldHandle handle{};
		uint64_t revision = 0;
	};
	const auto renderField = [&](WindowId window, ResourceKey key, std::string_view initial,
								 std::string_view replacement, bool recreate,
								 FieldHandle previousHandle = {}) {
		RendererService::activeService()->advanceCompletions();
		FLOWUI_CHECK(app.pollEvents());
		FLOWUI_CHECK(app.beginFrame(window));
		auto& ui = test::requireValue(app.ui(window)).get();
		auto& fields = ui.inputFields();
		if (recreate)
			FLOWUI_CHECK(fields.removeField(key));
		FieldRequest request{
			.initialText = initial,
			.layout = {.viewportWidth = 200, .viewportHeight = 28},
			.textElementId = CLAY_ID("recording.named.field.text"),
			.contentElementId = CLAY_ID("recording.named.field.content"),
		};
		auto field = fields.requestField(key, request);
		if (!replacement.empty()) {
			FLOWUI_CHECK(fields.replaceText(key, replacement));
			field = fields.requestField(key, request);
		}
		FieldSnapshot snapshot{.text = test::requireValue(field.text.copy()),
							   .handle = field.field,
							   .revision = field.revision};
		FLOWUI_CHECK(!field.visibleLines.empty());
		const auto& line = field.visibleLines.front();
		const FieldTextSpanSubmission submission{
			.logicalRange = line.logicalRange,
			.textElementId = request.textElementId,
			.visualLineIndex = line.visualLineIndex,
		};
		if (previousHandle)
			FLOWUI_CHECK(!fields.submitTextSpan(previousHandle, submission));
		Clay_ElementDeclaration content{};
		content.layout.sizing = {CLAY_SIZING_FIXED(200), CLAY_SIZING_FIXED(28)};
		CLAY(request.contentElementId, content) {
			CLAY(request.textElementId, line.declaration) {
				Clay_TextElementConfig style{};
				style.fontSize = request.layout.fontSize;
				CLAY_TEXT(ui.toClayString(line.text), CLAY_TEXT_CONFIG(style));
			}
		}
		FLOWUI_CHECK(fields.submitTextSpan(field.field, submission));
		// The resource/element tag must distinguish identical numeric bits.
		const GlobalFlowID elementId{.value = search.value};
		auto elementRequest = request;
		elementRequest.initialText = "independent element";
		elementRequest.textElementId = CLAY_ID("recording.named.element.text");
		elementRequest.contentElementId = CLAY_ID("recording.named.element.content");
		const auto elementField = fields.requestField(elementId, elementRequest);
		FLOWUI_CHECK(test::requireValue(elementField.text.copy()) == "independent element");
		FLOWUI_CHECK(elementField.field.value != field.field.value);
		FLOWUI_CHECK(app.endFrame(window));
		FLOWUI_CHECK(app.drawFrame(window));
		return snapshot;
	};
	const uint32_t beforeCreation = missingEvents;
	const auto main = renderField(mainWindow, search, "main initial", "edited main", false);
	FLOWUI_CHECK(main.text == "edited main" && main.revision > 0);
	const auto second =
		renderField(secondWindow, ResourceKey::fromName(std::string{"recording.named.search"}),
					"second initial", {}, false);
	FLOWUI_CHECK(second.text == "second initial");
	FLOWUI_CHECK(missingEvents == beforeCreation);
	const auto retained = renderField(
		mainWindow, ResourceKey::fromName("recording.named.search").inWindow(mainWindow),
		"ignored initial", {}, false, main.handle);
	FLOWUI_CHECK(retained.text == "edited main" && retained.revision == main.revision);
	const auto secondRetained =
		renderField(secondWindow, search, "ignored second", {}, false, second.handle);
	FLOWUI_CHECK(secondRetained.text == "second initial");
	const auto recreated =
		renderField(mainWindow, search, "fresh incarnation", {}, true, retained.handle);
	FLOWUI_CHECK(recreated.text == "fresh incarnation");
	FLOWUI_CHECK(recreated.handle.value != retained.handle.value);
	FLOWUI_CHECK(missingEvents == beforeCreation);
	RendererService::activeService()->advanceCompletions();
	FLOWUI_CHECK(app.destroyWindow(secondWindow));
}

} // namespace FlowUi::test::recording_resources
