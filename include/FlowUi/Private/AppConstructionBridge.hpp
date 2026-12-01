#pragma once
#include "FlowUi/Private/renderer/RendererInitializationConfig.hpp"
#include "FlowUi/Public/App.hpp"
namespace FlowUi::detail {
/** Fixed construction bridge keeps selected option types out of the ordinary public App surface. */
struct AppConstructionBridge {
	[[nodiscard]] static Result<App>
	create(const AppConfig& configuration,
		   const renderer::RendererInitializationConfig& initialization) noexcept;
};
} // namespace FlowUi::detail
