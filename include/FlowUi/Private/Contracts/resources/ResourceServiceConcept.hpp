#pragma once

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Public/Core/Service/resources/Resources.hpp"

namespace FlowUi::detail {

/** Owned candidate. Core publishes it only when preparation returns success. */
struct ResourceLayout {
	ResourceConfig framework;
	std::optional<ResourceRoot> application;
};

/** A host supplies filesystem locations. Only preparation may defer. The static framework
 * search also serves callers before launch and must never implicitly start a mount. */
template <class Service>
concept ResourceServiceConcept =
	requires(Service& service, const ResourceConfig& config, ResourceLayout& layout) {
		requires std::same_as<decltype(Service::contractRevision), const std::uint32_t>;
		requires Service::contractRevision == 1u;
		requires std::same_as<decltype(Service::mayDeferPreparation), const bool>;
		{ Service::frameworkConfig(config) } noexcept -> std::same_as<Result<ResourceConfig>>;
		{
			service.prepare(config, layout)
		} noexcept -> std::same_as<StepResult<Service::mayDeferPreparation>>;
		{ service.shutdown() } noexcept -> std::same_as<void>;
	};

} // namespace FlowUi::detail
