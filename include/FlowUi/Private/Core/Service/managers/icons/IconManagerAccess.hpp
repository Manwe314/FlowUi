#pragma once

#include "FlowUi/Private/Contracts/application/StepResult.hpp"
#include "FlowUi/Private/Core/Service/managers/icons/IconCacheController.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageBinding.hpp"
#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"

namespace FlowUi::detail::icon {

/** Internal lifecycle/verification access, with the same ownership preconditions as App. */
struct IconManagerAccess {
	static void initialize(
		IconManager& manager, storage::StorageBinding& binding, const IconManagerConfig& config,
		IconGenerationFailurePolicy generationPolicy = IconGenerationFailurePolicy::FailRequest) {
		manager.init(binding, config, generationPolicy, CacheCapacityPolicy::RejectOperation);
	}
	/** Only the initial page clear gates setup on asynchronous transfer providers. */
	[[nodiscard]] static Result<RuntimeStep> checkStartupUpload(IconManager& manager) noexcept {
		return checkStartupClear(manager.storage_->system(), manager.controller_->startupClear);
	}

	template <class Storage>
	[[nodiscard]] static Result<RuntimeStep>
	checkStartupClear(const Storage& system, storage::UploadTicket& ticket) noexcept {
		if (!ticket)
			return RuntimeStep::Ready;
		const auto state = system.uploadState(ticket);
		switch (state) {
		case storage::ResourceState::Queued:
		case storage::ResourceState::Decoding:
		case storage::ResourceState::Uploading:
			return RuntimeStep::Pending;
		case storage::ResourceState::Ready:
			ticket = {};
			return RuntimeStep::Ready;
		default:
			return unexpectedError(makeError(ErrorCode::ResourcePublicationFailed,
											 ErrorSite::IconPublishAtlas, ticket.value,
											 static_cast<std::uint64_t>(state)));
		}
	}
	static void destroy(IconManager& manager) noexcept { manager.destroy(); }
	[[nodiscard]] static manager_storage::IconVariantEntry& variant(IconManager& manager,
																	ResourceKey key, uint32_t width,
																	uint32_t height,
																	bool exact = false) {
		return manager.ensureVariantForRequest(key.value, width, height, exact);
	}
	[[nodiscard]] static manager_storage::IconTransientRasterResult
	raster(IconManager& manager, ResourceKey key, uint32_t width, uint32_t height) {
		return manager.rasterizeForAtlas(key.value, width, height);
	}
	static void prepare(IconManager& manager, Clay_RenderCommandArray& commands) {
		manager.prepareFrameTextures(commands, 1.0f, 1.0f);
	}
	static void beginTick(IconManager& manager) { manager.beginAppTick(); }
	[[nodiscard]] static const manager_storage::IconCacheController&
	controller(const IconManager& manager) noexcept {
		return *manager.controller_;
	}
};

} // namespace FlowUi::detail::icon
