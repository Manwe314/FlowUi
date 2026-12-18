#include "devSystems/devMonitoringAndReporting/memory/DevMemory.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <algorithm>
#include <atomic>
#include <mutex>
#include <unordered_map>

#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "devSystems/devMonitoringAndReporting/memory/DevMemorySources.hpp"
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
#include "devSystems/devMonitoringAndReporting/memory/DevEnvironmentMemoryProbe.hpp"
#endif

namespace FlowUi::devSystems {
namespace {

[[nodiscard]] constexpr MemoryMonitoringLevel compiledMemoryLevel() noexcept {
	return static_cast<MemoryMonitoringLevel>(FLOWUI_CONFIG_DEV_MEMORY_LEVEL);
}

[[nodiscard]] DevMemoryConfig normalizeConfig(DevMemoryConfig config) noexcept {
	const uint8_t requested = static_cast<uint8_t>(config.level);
	const uint8_t compiled = static_cast<uint8_t>(compiledMemoryLevel());
	config.level = static_cast<MemoryMonitoringLevel>(std::min(requested, compiled));
	config.producerEventCapacity = std::max(1u, config.producerEventCapacity);
	return config;
}

} // namespace

struct DevMemory::Impl {
	explicit Impl(DevMemoryConfig initialConfig)
		: config(normalizeConfig(initialConfig)), recorder(config.producerEventCapacity) {
		recorder.setLevel(config.level);
	}

	mutable std::mutex mutex{};
	::FlowUi::detail::MemoryDemandControl demand_control{};
	DevMemoryConfig config{};
	DevMemoryRecorder recorder;
	std::unordered_map<MemorySourceId, MemorySourceDescriptor> descriptors{};
	std::unordered_map<MemoryTuningTargetId, MemoryTuningTargetDescriptor> tuningTargets{};
	std::vector<RegisteredMemoryProbe> probes{};
	::FlowUi::detail::storage::StorageBinding* storage = nullptr;
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	DevEnvironmentMemoryProbe environment{};
#endif
	std::atomic<uint64_t> sourceCollisions{0u};
};

DevMemory::DevMemory(DevMemoryConfig config)
	: impl_(std::make_unique<Impl>(config)) {
	impl_->demand_control.enabled.store(
		impl_->config.level >= MemoryMonitoringLevel::SubsystemCapacity, std::memory_order_relaxed);
	for (const auto& source : memory_sources::kAll) (void)registerSource(source);
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	for (const auto& definition : FlowUi::detail::initial_capacity_definitions) {
		if (!definition.storage_member.empty())
			continue;
		const std::string label = std::string(definition.key) + " (probe interval maximum; " +
								  std::string(definition.scope) + ")";
		(void)registerSource(StaticMemorySourceDescriptor{
			.name = label,
			.id = definition.id(),
			.parent = memory_sources::initial_capacity_parent(definition),
			.tuningTarget = definition.id(),
			.domain = definition.key.starts_with("flowui.tuning.storage.") ||
							  definition.key.starts_with("flowui.tuning.allocator.")
						  ? MemoryDomain::StorageCpu
						  : MemoryDomain::ManagerCpu,
			.kind = MemorySourceKind::Container,
			.accuracy = MemoryAccuracy::Estimate});
	}
#endif
	for (auto& target : memory_sources::tuningTargets())
		(void)registerTuningTarget(target);
}

DevMemory::~DevMemory() = default;

#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
const ::FlowUi::detail::MemoryDemandControl* DevMemory::demand_control() const noexcept {
	return &impl_->demand_control;
}
#endif
void DevMemory::setConfig(const DevMemoryConfig& config) noexcept {
	std::scoped_lock lock(impl_->mutex);
	DevMemoryConfig normalized = normalizeConfig(config);
	// Producer capacity is fixed at construction so recording never reallocates.
	normalized.producerEventCapacity = impl_->recorder.capacity();
	impl_->config = normalized;
	const bool demand_enabled = normalized.level >= MemoryMonitoringLevel::SubsystemCapacity;
	if (impl_->demand_control.enabled.exchange(demand_enabled, std::memory_order_relaxed) !=
		demand_enabled)
		impl_->demand_control.generation.fetch_add(1, std::memory_order_relaxed);
	impl_->recorder.setLevel(normalized.level);
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
	impl_->environment.setConfig(normalized);
#endif
}

#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 1
Status DevMemory::initializeEnvironmentProbes(const GpuMemoryProbeBinding& binding) noexcept {
	impl_->environment.setConfig(config());
	return impl_->environment.bindGpuProbe(binding);
}

void DevMemory::detachEnvironmentProbes() noexcept {
	impl_->environment.detachGpuProbe();
}

void DevMemory::advanceGpuFrameIndex(uint32_t frameIndex) noexcept {
	impl_->environment.advanceGpuFrameIndex(frameIndex);
}

MemoryEnvironmentSnapshot DevMemory::sampleEnvironment(
	uint64_t nowNs,
	uint64_t safelyAttributableFlowUiCpuBytes,
	bool force) noexcept {
	return impl_->environment.sample(nowNs, safelyAttributableFlowUiCpuBytes, force);
}
#endif

DevMemoryConfig DevMemory::config() const noexcept {
	std::scoped_lock lock(impl_->mutex);
	return impl_->config;
}

MemoryMonitoringLevel DevMemory::compiledLevel() const noexcept { return compiledMemoryLevel(); }

bool DevMemory::registerSource(const StaticMemorySourceDescriptor& descriptor) {
	if (descriptor.id == 0u || descriptor.name.empty()) return false;
	std::scoped_lock lock(impl_->mutex);
	const auto existing = impl_->descriptors.find(descriptor.id);
	if (existing != impl_->descriptors.end()) {
		const MemorySourceDescriptor& current = existing->second;
		const bool identical = current.parent == descriptor.parent &&
			current.domain == descriptor.domain && current.kind == descriptor.kind &&
			current.name == descriptor.name && current.accuracy == descriptor.accuracy &&
			current.tuningTarget == descriptor.tuningTarget &&
			current.activeOnly == descriptor.activeOnly;
		if (!identical) impl_->sourceCollisions.fetch_add(1u, std::memory_order_relaxed);
		return identical;
	}
	impl_->descriptors.emplace(descriptor.id, MemorySourceDescriptor{
		.name = std::string(descriptor.name),
		.id = descriptor.id,
		.parent = descriptor.parent,
		.tuningTarget = descriptor.tuningTarget,
		.domain = descriptor.domain,
		.kind = descriptor.kind,
		.accuracy = descriptor.accuracy,
		.activeOnly = descriptor.activeOnly,
	});
	return true;
}

bool DevMemory::registerTuningTarget(const MemoryTuningTargetDescriptor& descriptor) {
	if (descriptor.id == 0u || descriptor.source == 0u || descriptor.configKey.empty() ||
		descriptor.alignment == 0u || descriptor.minimum > descriptor.maximum) return false;
	std::scoped_lock lock(impl_->mutex);
	const auto [it, inserted] = impl_->tuningTargets.emplace(descriptor.id, descriptor);
	if (inserted) return true;
	return it->second.source == descriptor.source && it->second.metric == descriptor.metric &&
		it->second.unit == descriptor.unit && it->second.configKey == descriptor.configKey;
}

bool DevMemory::registerProbe(const RegisteredMemoryProbe& probe) {
	if (probe.source == 0u || probe.owner == nullptr || probe.sample == nullptr) return false;
	std::scoped_lock lock(impl_->mutex);
	const auto duplicate = std::find_if(impl_->probes.begin(), impl_->probes.end(),
		[&](const RegisteredMemoryProbe& current) {
			return current.source == probe.source && current.owner == probe.owner;
		});
	if (duplicate != impl_->probes.end()) return duplicate->sample == probe.sample;
	impl_->probes.push_back(probe);
	return true;
}

void DevMemory::unregisterProbe(MemorySourceId source, const void* owner) noexcept {
	std::scoped_lock lock(impl_->mutex);
	std::erase_if(impl_->probes, [&](const RegisteredMemoryProbe& probe) {
		return probe.source == source && probe.owner == owner;
	});
}

std::vector<MemorySourceDescriptor> DevMemory::descriptorSnapshot() const {
	std::scoped_lock lock(impl_->mutex);
	std::vector<MemorySourceDescriptor> result;
	result.reserve(impl_->descriptors.size());
	for (const auto& [_, descriptor] : impl_->descriptors) result.push_back(descriptor);
	std::sort(result.begin(), result.end(), [](const auto& left, const auto& right) {
		return left.id < right.id;
	});
	return result;
}

bool DevMemory::tracksExternalLifetime(MemorySourceId source) const noexcept {
	std::scoped_lock lock(impl_->mutex);
	const auto descriptor = impl_->descriptors.find(source);
	return descriptor != impl_->descriptors.end() && descriptor->second.activeOnly;
}

std::vector<MemoryTuningTargetDescriptor> DevMemory::tuningTargetSnapshot() const {
	std::scoped_lock lock(impl_->mutex);
	std::vector<MemoryTuningTargetDescriptor> result;
	result.reserve(impl_->tuningTargets.size());
	for (const auto& [_, descriptor] : impl_->tuningTargets) result.push_back(descriptor);
	std::sort(result.begin(), result.end(), [](const auto& left, const auto& right) {
		return left.id < right.id;
	});
	return result;
}

std::vector<RegisteredMemoryProbe> DevMemory::probeSnapshot() const {
	std::scoped_lock lock(impl_->mutex);
	return impl_->probes;
}

DevMemoryRecorder& DevMemory::recorder() noexcept { return impl_->recorder; }
const DevMemoryRecorder& DevMemory::recorder() const noexcept { return impl_->recorder; }

MemoryQualitySnapshot DevMemory::qualitySnapshot() const noexcept {
	MemoryQualitySnapshot result = impl_->recorder.qualitySnapshot();
	result.sourceCollisions = impl_->sourceCollisions.load(std::memory_order_relaxed);
	return result;
}

void DevMemory::setStorageSystem(::FlowUi::detail::storage::StorageBinding* storage) noexcept {
	std::scoped_lock lock(impl_->mutex);
	impl_->storage = storage;
}

bool DevMemory::appendStorageSnapshot(
	const ::FlowUi::detail::storage::StorageMemorySnapshotRequest& request,
	::FlowUi::detail::storage::StorageMemorySnapshot& destination) const noexcept {
	try {
		::FlowUi::detail::storage::StorageBinding* storage = nullptr;
		{
			std::scoped_lock lock(impl_->mutex);
			storage = impl_->storage;
		}
		if (!storage) return false;
		storage->system().appendMemorySnapshot(request, destination);
		return true;
	} catch (...) {
		return false;
	}
}

} // namespace FlowUi::devSystems

#endif
