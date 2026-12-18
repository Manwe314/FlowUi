#include "FlowUi/Private/Core/Runtime/access/NativeAppAccess.hpp"

#include "FlowUi/Private/Core/Runtime/AppRuntime.hpp"
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

namespace FlowUi::detail {

Result<std::reference_wrapper<renderer::ActiveRendererManifest::Service>>
NativeAppAccess::viewportRenderer(AppService& app, bool requireIdle) noexcept try {
	auto& state = app.runtime_.requireReadyState();
	if (requireIdle) {
		state.requireQuiescent();
		state.requireGraphicsRunning();
		if (state.cleanupEntered)
			return unexpectedError(
				makeError(ErrorCode::FramePhaseViolation, ErrorSite::ViewportPrepare));
	}
	return std::ref(state.rendererService);
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
}

renderer::ActiveRendererManifest::Service&
NativeAppAccess::requireReceiptRenderer(const AppService& app) {
	auto& owner = app.runtime_;
	app_runtime::requireSuccess(owner.checkOwnerThread());
	if (!owner.state_)
		throw FlowUiException(makeError(ErrorCode::AppUnavailable, ErrorSite::ViewportPrepare));
	auto& state = *owner.state_;
	// A registered cleanup callback can inspect and release receipts after certification.
	if (!owner.servicesReady_ &&
		(!state.cleanupEntered ||
		 state.cleanupPhase != AppRuntime::RuntimeState::CleanupPhase::Disposing ||
		 !state.rendererService.terminalDisposalAccess()))
		throw FlowUiException(makeError(ErrorCode::AppUnavailable, ErrorSite::ViewportPrepare));
	return state.rendererService;
}

Result<std::reference_wrapper<renderer::ActiveRendererManifest::Service>>
NativeAppAccess::receiptRenderer(AppService& app) noexcept try {
	return std::ref(requireReceiptRenderer(app));
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
}

Result<std::reference_wrapper<const renderer::ActiveRendererManifest::Service>>
NativeAppAccess::receiptRenderer(const AppService& app) noexcept try {
	return std::cref(requireReceiptRenderer(app));
} catch (...) {
	return unexpectedError(currentExceptionError(ErrorSite::ViewportPrepare));
}

} // namespace FlowUi::detail
