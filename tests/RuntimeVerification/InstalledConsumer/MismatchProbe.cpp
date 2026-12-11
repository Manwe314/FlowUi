#include "FlowUi.hpp"

int main() {
	const FlowUi::AppConfig config;
	return FlowUi::run(config, [](FlowUi::AppService&, FlowUi::UiManager&) {}).has_value() ? 0 : 1;
}
