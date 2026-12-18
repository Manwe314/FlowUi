#pragma once
#include "FlowUi/Public/Core/BootStrap/configuration/RendererConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
namespace FlowUi::detail::renderer {
/** Reject invalid scheduling/enumeration requests before host or native resource acquisition. */
[[nodiscard]] inline Status
validateRendererConfiguration(const RendererConfig& configuration) noexcept {
	if (configuration.framesInFlight == 0 ||
		configuration.framesInFlight > maximumRendererFramesInFlight ||
		static_cast<uint8_t>(configuration.presentMode) >
			static_cast<uint8_t>(PresentMode::Immediate) ||
		static_cast<uint8_t>(configuration.initializationModel) >
			static_cast<uint8_t>(RendererInitializationModel::Deferred))
		return unexpectedError(
			makeError(ErrorCode::RendererConfigurationInvalid, ErrorSite::AppInitialize));
	return {};
}
} // namespace FlowUi::detail::renderer
