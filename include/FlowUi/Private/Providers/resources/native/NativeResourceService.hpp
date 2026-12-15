#pragma once
#include "FlowUi/Private/Contracts/resources/ResourceServiceConcept.hpp"

namespace FlowUi::detail {

class NativeResourceService final {
public:
	static constexpr std::uint32_t contractRevision = 1u;
	static constexpr bool mayDeferPreparation = false;

	[[nodiscard]] static Result<ResourceConfig>
	frameworkConfig(const ResourceConfig& config) noexcept;
	[[nodiscard]] Status prepare(const ResourceConfig& config, ResourceLayout& layout) noexcept;
	void shutdown() noexcept { prepared_ = false; }

private:
	bool prepared_ = false;
};

} // namespace FlowUi::detail
