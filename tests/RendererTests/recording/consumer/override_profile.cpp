#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#if FLOW_UI_DEV_MODE
#undef FLOW_UI_DEV_MODE
#define FLOW_UI_DEV_MODE 0
#else
#undef FLOW_UI_DEV_MODE
#define FLOW_UI_DEV_MODE 1
#endif
#include "FlowUi.hpp"

int main() {
	const auto incompatible = FlowUi::makeApplication({});
	return !incompatible &&
				   incompatible.error().code == FlowUi::ErrorCode::RendererConfigurationInvalid
			   ? 0
			   : 1;
}
