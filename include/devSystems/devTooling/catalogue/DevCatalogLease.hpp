#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#if FLOWUI_CONFIG_DEV_MODE

#include <vector>

#include "FlowUi/Public/Core/Service/identificationTypes/TextureHandle.hpp"

namespace FlowUi::detail::storage {
class StorageBinding;
}

namespace FlowUi::devSystems::tooling {

/**
 * @brief Move-only lease for generation-checked inspection textures.
 *
 * Destruction releases the retained bindings. Keep the backing storage owner alive through the
 * lease.
 */
class DevCatalogLease {
public:
	/** @brief Construct an empty lease that retains no textures. */
	DevCatalogLease() = default;
	/** @brief Release every retained texture binding; never destroy application-owned texture sources. */
	~DevCatalogLease();
	/** Only one lease can release these retained bindings. */
	DevCatalogLease(const DevCatalogLease&) = delete;
	/** Copy assignment would duplicate responsibility for releasing bindings. */
	DevCatalogLease& operator=(const DevCatalogLease&) = delete;
	/** @brief Transfer retained texture bindings and leave other empty. */
	DevCatalogLease(DevCatalogLease&& other) noexcept;
	/** @brief Release existing bindings, transfer those from other, and leave other empty. */
	DevCatalogLease& operator=(DevCatalogLease&& other) noexcept;

	/** @brief Return whether this lease has backing storage and at least one retained binding. */
	[[nodiscard]] bool isValid() const noexcept { return storage_ && !textures_.empty(); }
	/** @brief Return the number of texture bindings retained by this lease. */
	[[nodiscard]] std::size_t resourceCount() const noexcept { return textures_.size(); }

private:
	friend class DevCatalogues;
	DevCatalogLease(::FlowUi::detail::storage::StorageBinding* storage,
					std::vector<TextureHandle> textures) noexcept;
	void release() noexcept;

	::FlowUi::detail::storage::StorageBinding* storage_ = nullptr;
	std::vector<TextureHandle> textures_{};
};

} // namespace FlowUi::devSystems::tooling

#endif
