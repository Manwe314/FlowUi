#include "FlowUi/Private/Core/Service/managers/viewports/ViewportRegistry.hpp"
#include "FlowUi/Private/Core/BootStrap/providerSelection/renderer/RendererViewportSelection.hpp"
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"
namespace FlowUi::detail::manager_storage {
ViewportRegistry::ViewportRegistry(storage::ActiveStorageSystem& storageSystem,
								   WindowId owningWindow, uint32_t frameCount)
	: storage(&storageSystem), window(owningWindow), framesInFlight(std::max(1u, frameCount)) {
	productions.reserve(64);
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	capacity_demand.bind(storageSystem.memory_demand_control());
#endif
	::FlowUi::detail::reserve_initial_capacity(
		records, storageSystem.initial_memory_capacity(
					 FlowUi::detail::InitialCapacityTarget::viewports_records));
	::FlowUi::detail::reserve_initial_capacity(
		facades, storageSystem.initial_memory_capacity(
					 FlowUi::detail::InitialCapacityTarget::viewports_facades));
	::FlowUi::detail::reserve_initial_capacity(
		textureOwners, storageSystem.initial_memory_capacity(
						   FlowUi::detail::InitialCapacityTarget::viewports_texture_owners));
	::FlowUi::detail::reserve_initial_capacity(
		retired, storageSystem.initial_memory_capacity(
					 FlowUi::detail::InitialCapacityTarget::viewports_retired));
	const storage::StringId name = storageSystem.intern("flowui.viewport.sampler");
	sampler = storageSystem.acquireSampler(storage::SamplerDesc{
		.debugName = name,
		.minFilter = storage::FilterMode::Linear,
		.magFilter = storage::FilterMode::Linear,
		.addressU = storage::AddressMode::ClampToEdge,
		.addressV = storage::AddressMode::ClampToEdge,
		.addressW = storage::AddressMode::ClampToEdge,
	});
}
ViewportRegistry::~ViewportRegistry() noexcept {
	try {
		if (sampler)
			storage->releaseSampler(sampler);
	} catch (...) {}
}
bool ViewportRegistry::productionLocks(ViewportId producer) const noexcept {
	return std::ranges::any_of(productions, [producer](const ViewportProductionRecord& production) {
		return production.snapshot.state == ViewportProductionState::Pending && production.isolated &&
			std::ranges::find(production.inputs, producer, &ViewportProductionInput::producer) != production.inputs.end();
	});
}
} // namespace FlowUi::detail::manager_storage
