#include <FlowUi/Public/Core/BootStrap/Flow.hpp>

#include <cstdint>
#include <cstdio>
#include <variant>

int main() {
	FlowUi::AppConfig config;
	config.resources.use_build_directory = false;
	config.renderer.enableDebugUtils = false;
	config.renderer.enableValidation = false;
	config.window.width = 640;
	config.window.height = 420;

	constexpr std::uint32_t frames = 120;
	std::uint32_t built = 0;
	bool accepted = false;
	const auto result =
		FlowUi::run(config, [&](FlowUi::AppService& app, FlowUi::UiManager& ui) -> FlowUi::Status {
			if (built == frames) {
				const auto stats = app.rendererDiagnostics();
				if (!stats)
					return FlowUi::unexpectedError(stats.error());
				accepted = stats->acceptedSubmissionCount >= frames && !stats->lost &&
						   stats->rejectedSubmissionCount == 0 &&
						   stats->quarantinedSubmissionCount == 0;
				return app.requestStop();
			}
			Clay_ElementDeclaration grid{};
			grid.layout.layoutDirection = CLAY_TOP_TO_BOTTOM;
			grid.layout.childGap = 2;
			Clay_ElementDeclaration row{};
			row.layout.childGap = 2;
			Clay_ElementDeclaration tile{};
			tile.layout.sizing = {CLAY_SIZING_FIXED(32), CLAY_SIZING_FIXED(20)};
			tile.backgroundColor = {static_cast<float>(64 + built), 112, 160, 255};
			std::uint32_t count = 0;
			CLAY(CLAY_ID("SdkGrid"), grid) {
				for (std::uint32_t rowIndex = 0; rowIndex < 16; ++rowIndex) {
					CLAY(CLAY_IDI("SdkRow", rowIndex), row) {
						for (std::uint32_t column = 0; column < 16; ++column) {
							CLAY(CLAY_IDI("SdkTile", rowIndex * 16 + column), tile) {
								++count;
							}
						}
					}
				}
			}
			if (count != 256)
				return FlowUi::unexpectedError(
					FlowUi::makeError(FlowUi::ErrorCode::InternalInvariantBroken,
									  FlowUi::ErrorSite::AppFrameDispatch));
			++built;
			return ui.frameStatus();
		});
	const auto* completed = std::get_if<FlowUi::RunCompleted>(&result);
	if (!completed || !completed->terminalStatus || !accepted) {
		std::fprintf(stderr, "SDK probe failed after %u builds\n", built);
		return 1;
	}
	std::printf("SDK probe retired after %u builds of 256 tiles\n", built);
	return 0;
}
