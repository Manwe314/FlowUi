#include "FlowUi.hpp"

int main() {
	const FlowUi::AppConfig config;
	const auto result = FlowUi::run(config, [](FlowUi::AppService&, FlowUi::UiManager&) {});
	return std::holds_alternative<FlowUi::RunRejected>(result) ? 1 : 0;
}
