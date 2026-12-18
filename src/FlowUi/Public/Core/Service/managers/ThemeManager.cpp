#include "FlowUi/Public/Core/Service/managers/ThemeManager.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/memory/DevMemoryProbe.hpp"
#endif
#include "FlowUi/Private/Core/Service/managers/themes/ThemeStorageController.hpp"

namespace FlowUi {
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
void ThemeManager::appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept {
	if (controller_) controller_->appendDevMemorySamples(sink);
}
#endif

ThemeManager::ThemeManager() noexcept = default;

ThemeManager::~ThemeManager() {
	destroy();
}

void ThemeManager::init(detail::storage::StorageBinding& storage) {
	if (!controller_) controller_ = std::make_unique<detail::manager_storage::ThemeStorageController>();
	storage_ = &storage;
	if (controller_) {
		controller_->init(storage);
	}
}

void ThemeManager::destroy() noexcept {
#if FLOWUI_CONFIG_DEV_MODE
	dev_previews_.clear();
#endif
	if (controller_) {
		controller_->shutdown();
	}
	storage_ = nullptr;
}

void ThemeManager::applyStagedMutations() {
	if (controller_) {
		controller_->applyStagedMutations();
	}
}

#if FLOWUI_CONFIG_DEV_MODE
namespace {
struct DevThemeVisitBridge {
	void* userData = nullptr;
	ThemeManager::DevThemePayloadVisitor visitor = nullptr;
};

bool visitDevThemePayload(
	void* userData,
	const detail::manager_storage::ThemeStorageController::DevPayloadView& view) noexcept {
	auto& bridge = *static_cast<DevThemeVisitBridge*>(userData);
	return bridge.visitor(bridge.userData, ThemeManager::DevThemePayloadView{
											   .variantKey = view.variantKey,
											   .type = view.type,
											   .typeName = view.typeName,
											   .variant = view.variant,
											   .payload = view.payload,
											   .authored = view.authored,
											   .startup = view.startup,
											   .payloadSize = view.payloadSize,
											   .revision = view.revision,
											   .active = view.active,
										   });
}
} // namespace

bool ThemeManager::visitDevThemePayloads(
	void* userData,
	DevThemePayloadVisitor visitor) const noexcept {
	if (!controller_ || !visitor) return false;
	DevThemeVisitBridge bridge{.userData = userData, .visitor = visitor};
	return controller_->visitDevPayloads(&bridge, &visitDevThemePayload);
}

Status ThemeManager::clone_dev_variant(devSystems::tooling::DevTypeId type, ResourceKey source,
									   ResourceKey destination) noexcept {
	if (!controller_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeRegisterVariant));
    const auto normalizedSource = detail::managerStorage::normalizeResourceKey(
		source, ResourceDomain::Theme, detail::managerStorage::ResourceScope::AppShared);
	if (!normalizedSource)
		return unexpectedError(normalizedSource.error());
	const auto normalizedDestination = detail::managerStorage::normalizeResourceKey(
		destination, ResourceDomain::Theme, detail::managerStorage::ResourceScope::AppShared);
	if (!normalizedDestination)
		return unexpectedError(normalizedDestination.error());
	try {
		if (controller_->clone_dev_variant(type, source, destination))
			return {};
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(
			makeError(ErrorCode::ThemeVariantNotFound, ErrorSite::ThemeRegisterVariant));
	}
	return unexpectedError(
		makeError(ErrorCode::ThemeVariantNotFound, ErrorSite::ThemeRegisterVariant));
}

Status ThemeManager::set_dev_active_variant(devSystems::tooling::DevTypeId type,
											ResourceKey variant) noexcept {
	if (!controller_)
		return unexpectedError(
			makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeSetActiveVariant));
    const auto normalized = detail::managerStorage::normalizeResourceKey(
		variant, ResourceDomain::Theme, detail::managerStorage::ResourceScope::AppShared);
	if (!normalized)
		return unexpectedError(normalized.error());
	if (!controller_->set_dev_active_variant(type, variant))
		return unexpectedError(
			makeError(ErrorCode::ThemeVariantNotFound, ErrorSite::ThemeSetActiveVariant));
	return {};
}

std::uint64_t ThemeManager::devRevision() const noexcept {
	return storage_ ? storage_->system().managerSharedRevision() : 0;
}

std::size_t ThemeManager::devThemeCount() const noexcept {
	return controller_ ? controller_->devPayloadCount() : 0;
}

bool ThemeManager::visitDevCatalogueThemes(
	void* userData,
	DevThemePayloadVisitor visitor) const noexcept {
	return visitDevThemePayloads(userData, visitor);
}

devSystems::tooling::DevValueOperationStatus ThemeManager::assignDevThemeField(
	devSystems::tooling::DevTypeId type,
	std::string_view variant,
	std::span<const devSystems::tooling::DevFieldOps* const> ownerPath,
	const devSystems::tooling::DevFieldOps& field,
	const void* source,
	ResourceKey variantKey) noexcept {
	if (!controller_) return devSystems::tooling::DevValueOperationStatus::NullDestination;
	return controller_->assignDevField(type, variant, ownerPath, field, source, variantKey);
}

Result<std::string_view> ThemeManager::retain_dev_resource_key(std::string_view key) const noexcept {
	if (!storage_)
		return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeRegisterVariant));
	try {
		const auto identity = storage_->system().intern(key);
		const auto retained = storage_->system().string(identity);
		if (retained != key)
			return unexpectedError(makeError(ErrorCode::ThemeMutationFailed, ErrorSite::ThemeRegisterVariant));
		return retained;
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::AllocationFailed, ErrorSite::ThemeRegisterVariant));
	}
}
#endif

} // namespace FlowUi
