#pragma once

#include <functional>

#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererTypesSelection.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"

namespace FlowUi {
class AppService;

namespace detail {

/** Checked service access for operations owned by the selected native renderer extension. */
struct NativeAppAccess {
	[[nodiscard]] static Result<std::reference_wrapper<renderer::ActiveRendererManifest::Service>>
	viewportRenderer(AppService& app, bool requireIdle = false) noexcept;

	[[nodiscard]] static Result<std::reference_wrapper<renderer::ActiveRendererManifest::Service>>
	receiptRenderer(AppService& app) noexcept;

	[[nodiscard]] static Result<
		std::reference_wrapper<const renderer::ActiveRendererManifest::Service>>
	receiptRenderer(const AppService& app) noexcept;

private:
	[[nodiscard]] static renderer::ActiveRendererManifest::Service&
	requireReceiptRenderer(const AppService& app);
};

} // namespace detail
} // namespace FlowUi
