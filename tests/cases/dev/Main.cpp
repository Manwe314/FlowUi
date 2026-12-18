#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "support/Checks.hpp"
#include <array>
#include <string_view>

void verifyCapacity();
void verifyTheme();
void verifyTimeline();
void verifyPerformance();
void verifyChanges();
void verifyDiagnostics();
void verifyCatalogue();
void verifyReporting();
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
void verifyImage();
void verifyInteraction();
void verifyVerification();
void verifyTransport();
void verifySchema();
#endif

int main(int argumentCount, char** arguments) {
	struct Case {
		std::string_view id;
		void (*verify)();
	};
	constexpr std::array cases{
		Case{"capacity", &verifyCapacity},
		Case{"theme", &verifyTheme},
		Case{"timeline", &verifyTimeline},
		Case{"performance", &verifyPerformance},
		Case{"changes", &verifyChanges},
		Case{"diagnostics", &verifyDiagnostics},
		Case{"catalogue", &verifyCatalogue},
		Case{"reporting", &verifyReporting},
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW
		Case{"image", &verifyImage},
		Case{"interaction", &verifyInteraction},
		Case{"verification", &verifyVerification},
		Case{"transport", &verifyTransport},
		Case{"schema", &verifySchema},
#endif
	};
	if (argumentCount != 2)
		return 2;
	for (const auto& test : cases) {
		if (test.id == arguments[1]) {
			test.verify();
			FlowUi::test::checkpoint(test.id);
			return FlowUi::test::finish();
		}
	}
	return 2;
}
