#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#include <functional>
#include <memory>
#include <stdexcept>
#include <span>
#include <string_view>

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorCodeTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorSites.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorValue.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Exception.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#include "devSystems/devTooling/bake/DevBakedChanges.hpp"
#include "FlowUi/Private/Core/Service/managers/themes/ThemeStorageController.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devTooling/schema/DevSchemaRegistry.hpp"
#endif

namespace FlowUi {

namespace detail {
class AppRuntime;
}
class AppService;
class UiManager;

namespace detail::storage {
class StorageBinding;
}
namespace devSystems { class MemorySampleSink; }
#if FLOWUI_CONFIG_DEV_MODE
namespace devSystems::tooling { class DevOverrideCapture; class DevOverrideEngine; }
#endif

/**
 * @defgroup flowui_theme_manager Theme Manager
 * @brief Theme struct registration, variant management, and active theme dispatch.
 * @{
 */

/**
 * @brief Register, select and update typed theme variants.
 *
 * ThemeManager owns registered user and library theme structs. Applications access
 * ThemeManager via AppService::themes() to register theme structs, select active variants,
 * query theme values, or queue frame-boundary theme updates. A variant key is
 * app-wide, with domain Theme or Auto and no explicit window. Runtime names
 * supplied to ResourceKey::fromName() must remain valid while the key is used.
 */
class ThemeManager {
public:
	/**
	 * @brief Construct a detached manager; application code normally obtains the initialized App-owned manager.
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	ThemeManager() noexcept;
	/**
	 * @brief Release owned service data. The application runtime controls this manager lifetime.
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	~ThemeManager() noexcept;

	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	ThemeManager(const ThemeManager&) = delete;
	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	ThemeManager& operator=(const ThemeManager&) = delete;

	/**
	 * @brief Store an owned copy under an app-wide variant key.
	 *
	 * The first variant for a type becomes active even when makeActive is false.
	 * Otherwise true selects this variant immediately. Validation failures return
	 * a failed Status. Copy, assignment or allocation exceptions can propagate.
	 * Discard a partially assigned payload after a failed replacement.
	 *
	 * @par Example
	 * @code{.cpp}
	 * const auto variant = FlowUi::ResourceKey::fromName("light");
	 * auto result = themes.registerTheme(variant, FlowUi::FlowUiTheme::light(), false);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T>
	[[nodiscard]] Status registerTheme(ResourceKey variantName, const T& themeData,
									   bool makeActive = true) {
		if (!controller_ || !storage_) {
			return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeRegisterVariant));
		}
		const auto normalized = detail::managerStorage::normalizeResourceKey(
			variantName, ResourceDomain::Theme, detail::managerStorage::ResourceScope::AppShared);
		if (!normalized)
			return unexpectedError(normalized.error());
		const auto writable = detail::catchResult<Status>(ErrorSite::ThemeRegisterVariant, [&] {
			detail::storage::StorageRecordAccess{*storage_}.noteManagerMutation(InvalidWindowId);
			return Status{};
		});
		if (!writable) return writable;
#if FLOWUI_CONFIG_DEV_MODE
		if (devSchemaRegistry_) devSchemaRegistry_->ensureTheme<T>();
#endif
		T ownedThemeData = themeData;
#if FLOWUI_CONFIG_DEV_MODE
		const T authored = themeData;
#endif
#if FLOWUI_CONFIG_BAKED_CHANGES
		baked::applyBakedThemeDefaults<T>(variantName, ownedThemeData);
#endif

		controller_->registerThemeVariant<T>(variantName.withDomain(ResourceDomain::Theme),
											 std::move(ownedThemeData), makeActive
#if FLOWUI_CONFIG_DEV_MODE
											 ,
											 &authored
#endif
		);
		return {};
	}

	/**
	 * @brief Store an owned copy under the variant name "default".
	 *
	 * The first variant for a type becomes active even when makeActive is false.
	 * Otherwise true selects this variant immediately. Validation failures return
	 * a failed Status. Copy, assignment or allocation exceptions can propagate.
	 * Discard a partially assigned payload after a failed replacement.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = themes.registerTheme<FlowUi::FlowUiTheme>(FlowUi::FlowUiTheme::dark());
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T>
	[[nodiscard]] Status registerTheme(const T& themeData, bool makeActive = true) {
		return registerTheme<T>("default", themeData, makeActive);
	}

	/**
	 * @brief Select a previously registered variant for this theme type. Missing initialization/type/variant failures are returned in Status.
	 *
	 * FlowUi validation failures return a failed Status. Other exceptions during
	 * name preparation or allocation propagate.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = themes.setActiveVariant<FlowUi::FlowUiTheme>("light");
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T>
	[[nodiscard]] Status setActiveVariant(ResourceKey variantName) try {
		if (!controller_) return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeSetActiveVariant));
		const auto normalized = detail::managerStorage::normalizeResourceKey(
			variantName, ResourceDomain::Theme, detail::managerStorage::ResourceScope::AppShared);
		if (!normalized)
			return unexpectedError(normalized.error());
		const auto variantId = normalized->name;
		if (!controller_->hasThemeType<T>()) {
			const auto error =
				makeError(ErrorCode::ThemeTypeNotFound, ErrorSite::ThemeSetActiveVariant);
#if FLOWUI_CONFIG_DEV_MODE
			detail::managerStorage::captureResourceRequestFailure(
				error, variantName.withDomain(ResourceDomain::Theme), detail::typeToken<T>());
#endif
			return unexpectedError(error);
		}
		if (!controller_->setActiveVariant<T>(variantId)) {
			const auto error =
				makeError(ErrorCode::ThemeVariantNotFound, ErrorSite::ThemeSetActiveVariant);
#if FLOWUI_CONFIG_DEV_MODE
			detail::managerStorage::captureResourceRequestFailure(
				error, variantName.withDomain(ResourceDomain::Theme), detail::typeToken<T>());
#endif
			return unexpectedError(error);
		}
		return {};
	} catch (const FlowUiException& exception) {
		return unexpectedError(exception.error());
	}

	/**
	 * @brief Borrow the active registered payload through Result<reference_wrapper<const T>>; missing initialization or active variant is an error.
	 *
	 * After checking the result, borrow the payload with result->get().
	 * Reacquire it after registry mutation or variant replacement. The borrow
	 * expires on manager teardown.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = themes.getActiveTheme<FlowUi::FlowUiTheme>();
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const FlowUi::FlowUiTheme& theme = result->get();
	 * const float fontSize = theme.fontSizeMedium;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T>
	[[nodiscard]] Result<std::reference_wrapper<const T>> getActiveTheme() const noexcept try {
		if (!controller_) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeLookupActiveVariant));
		}
		const T* ptr = controller_->getActiveThemeVariant<T>();
		if (!ptr) {
			throw FlowUiException(makeError(ErrorCode::ThemeActiveVariantMissing, ErrorSite::ThemeLookupActiveVariant));
		}
		return std::cref(*ptr);
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::ThemeLookupActiveVariant));
	}

	/**
	 * @brief Borrow one named registered payload through Result<reference_wrapper<const T>>; missing initialization or variant is an error.
	 *
	 * After checking the result, borrow the payload with result->get().
	 * Reacquire it after registry mutation or variant replacement. The borrow
	 * expires on manager teardown.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = themes.getTheme<FlowUi::FlowUiTheme>("light");
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const FlowUi::FlowUiTheme& theme = result->get();
	 * const float fontSize = theme.fontSizeMedium;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T>
	[[nodiscard]] Result<std::reference_wrapper<const T>>
	getTheme(ResourceKey variantName) const noexcept try {
		if (!controller_) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeLookupActiveVariant));
		}
		const auto normalized = detail::managerStorage::normalizeResourceKey(
			variantName, ResourceDomain::Theme, detail::managerStorage::ResourceScope::AppShared);
		if (!normalized)
			return unexpectedError(normalized.error());
		const auto variantId = normalized->name;
		const T* ptr = controller_->getThemeVariant<T>(variantId);
		if (!ptr) {
			const auto error =
				makeError(ErrorCode::ThemeVariantNotFound, ErrorSite::ThemeLookupActiveVariant);
#if FLOWUI_CONFIG_DEV_MODE
			detail::managerStorage::captureResourceRequestFailure(
				error, variantName.withDomain(ResourceDomain::Theme), detail::typeToken<T>());
#endif
			return unexpectedError(error);
		}
		return std::cref(*ptr);
	} catch (...) {
		return unexpectedError(detail::currentExceptionError(ErrorSite::ThemeLookupActiveVariant));
	}

	/**
	 * @brief Queue a change to the named variant.
	 *
	 * Success confirms acceptance. Keep borrowed captures valid until the
	 * runtime applies the queued mutator.
	 *
	 * Initialization, type and variant failures return a failed Status.
	 * Constructing or storing the callback can throw. The mutator itself
	 * runs later and can throw when the runtime applies it.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = themes.updateTheme<FlowUi::FlowUiTheme>("light", [](FlowUi::FlowUiTheme& theme) { theme.fontSizeMedium = 16.0f; });
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T, typename Mutator>
	[[nodiscard]] Status updateTheme(ResourceKey variantName,
									 Mutator&& mutator) {
		if (!controller_) {
			return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeStageMutation));
		}
		const auto normalized = detail::managerStorage::normalizeResourceKey(
			variantName, ResourceDomain::Theme, detail::managerStorage::ResourceScope::AppShared);
		if (!normalized)
			return unexpectedError(normalized.error());
		const auto variantId = normalized->name;
		if (!controller_->hasThemeType<T>()) {
			const auto error =
				makeError(ErrorCode::ThemeTypeNotFound, ErrorSite::ThemeStageMutation);
#if FLOWUI_CONFIG_DEV_MODE
			detail::managerStorage::captureResourceRequestFailure(
				error, variantName.withDomain(ResourceDomain::Theme), detail::typeToken<T>());
#endif
			return unexpectedError(error);
		}
		if (!controller_->queueThemeMutation<T>(variantId, std::function<void(T&)>(std::forward<Mutator>(mutator)))) {
			const auto error =
				makeError(ErrorCode::ThemeVariantNotFound, ErrorSite::ThemeStageMutation);
#if FLOWUI_CONFIG_DEV_MODE
			detail::managerStorage::captureResourceRequestFailure(
				error, variantName.withDomain(ResourceDomain::Theme), detail::typeToken<T>());
#endif
			return unexpectedError(error);
		}
		return {};
	}

	/**
	 * @brief Queue a change to the variant active at the time of this call.
	 *
	 * The queue stores that variant's ID. Switching variants later leaves this
	 * mutation targeted at the original ID. Keep captures valid through application.
	 *
	 * Initialization, type and variant failures return a failed Status.
	 * Constructing or storing the callback can throw. The mutator itself
	 * runs later and can throw when the runtime applies it.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto result = themes.updateActiveTheme<FlowUi::FlowUiTheme>([](FlowUi::FlowUiTheme& theme) { theme.fontSizeMedium = 16.0f; });
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T, typename Mutator>
	[[nodiscard]] Status updateActiveTheme(Mutator&& mutator) {
		if (!controller_) {
			return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeStageMutation));
		}
		if (!controller_->hasThemeType<T>()) {
			return unexpectedError(makeError(ErrorCode::ThemeTypeNotFound, ErrorSite::ThemeStageMutation));
		}
		if (!controller_->queueActiveThemeMutation<T>(std::function<void(T&)>(std::forward<Mutator>(mutator)))) {
			return unexpectedError(makeError(ErrorCode::ThemeActiveVariantMissing, ErrorSite::ThemeStageMutation));
		}
		return {};
	}

	/**
	 * @brief Framework lifecycle wiring to the App-owned storage system. Application code obtains this manager through AppService::themes().
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	void init(detail::storage::StorageBinding& storage);

	/**
	 * @brief Release theme records and pending mutations during runtime teardown.
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	void destroy() noexcept;

	/**
	 * @brief Apply queued mutations between builds.
	 * The runtime calls this operation when UI output is no longer being built.
	 *
	 * Rejection before detaching the batch leaves it queued. If a mutator throws,
	 * its edits may persist. The exception propagates and remaining callbacks in
	 * the detached batch are discarded without retry.
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	void applyStagedMutations();
#if FLOWUI_CONFIG_DEV_MODE
	/** @brief A reproducible component example. Captures own example data and local state.
	 * Draw callbacks must not register previews or trigger application operations while building.
	 * Scenes declaring uses_local_theme resolve themes exclusively through UiManager::theme(). */
	struct DevThemePreview {
		/** @brief Retained example drawing callback invoked synchronously by the preview host. */
		std::function<void(AppService&, UiManager&)> draw{};
		/** @brief Owned name identifying this example within its theme type. */
		std::string debug_name{};
		/** @brief Whether all nested theme reads support UiManager's local theme resolver. */
		bool uses_local_theme = false;
	};
	/**
	 * @brief Register or replace a named development preview for every variant of T.
	 *
	 * Under FLOWUI_CONFIG_DEV_MODE both name and callback must be nonempty. Keep
	 * borrowed captures valid for the manager lifetime. Set uses_local_theme only
	 * when every nested lookup uses UiManager's scoped resolver. Preview code must
	 * avoid registering previews or triggering application operations.
	 * @return Storage failures within the call become Status errors. Constructing
	 * the std::function argument before the call can throw.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * const std::function<void(FlowUi::AppService&, FlowUi::UiManager&)> draw =
	 *     [](FlowUi::AppService&, FlowUi::UiManager& ui) {
	 *         auto themeResult = ui.flowTheme();
	 *         if (!themeResult) throw FlowUi::FlowUiException(themeResult.error());
	 *         const FlowUi::FlowUiTheme& theme = themeResult->get();
	 *         ui.createElement(counter, "theme-preview")
	 *             .setParameters({.width = theme.fontSizeMedium * 8.0f})
	 *             .draw();
	 *     };
	 * auto status = themes.registerDevPreview<FlowUi::FlowUiTheme>("Counter", draw, true);
	 * if (!status) {
	 *     throw FlowUi::FlowUiException(status.error());
	 * }
	 * #endif
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T>
	[[nodiscard]] Status registerDevPreview(std::string_view debug_name,
											const std::function<void(AppService&, UiManager&)>& draw,
											bool uses_local_theme = false) noexcept {
		if (debug_name.empty() || !draw)
			return unexpectedError(
				makeError(ErrorCode::ThemeMutationFailed, ErrorSite::ThemeRegisterVariant));
		try {
			for (auto& preview : dev_previews_)
				if (preview.theme_type == detail::typeHash<T>() &&
					preview.scene.debug_name == debug_name) {
					preview.scene.draw = draw;
					preview.scene.uses_local_theme = uses_local_theme;
					return {};
				}
			dev_previews_.emplace_back(DevPreviewEntry{
				DevThemePreview{draw, std::string(debug_name), uses_local_theme},
				detail::typeHash<T>()});
			return {};
		} catch (...) {
			return unexpectedError(detail::currentExceptionError(ErrorSite::ThemeRegisterVariant));
		}
	}
	/**
	 * @brief Build and register the development preview inside the error boundary.
	 *
	 * The same capture and scoped-theme rules apply as for the std::function overload.
	 * With FLOWUI_CONFIG_DEV_MODE, construction and registration failures return a
	 * failed Status. Drawing exceptions reach the enclosing frame boundary later.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * auto status = themes.registerDevPreview<FlowUi::FlowUiTheme>("Counter",
	 *     [](FlowUi::AppService&, FlowUi::UiManager& ui) {
	 *         auto themeResult = ui.flowTheme();
	 *         if (!themeResult) throw FlowUi::FlowUiException(themeResult.error());
	 *         const FlowUi::FlowUiTheme& theme = themeResult->get();
	 *         ui.createElement(counter, "theme-preview")
	 *             .setParameters({.width = theme.fontSizeMedium * 8.0f})
	 *             .draw();
	 *     }, true);
	 * if (!status) {
	 *     throw FlowUi::FlowUiException(status.error());
	 * }
	 * #endif
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename T, typename Draw>
		requires (!std::is_same_v<std::remove_cvref_t<Draw>, std::function<void(AppService&, UiManager&)>>)
	[[nodiscard]] Status registerDevPreview(std::string_view debugName, Draw&& draw,
										 bool usesLocalTheme = false) noexcept {
		return detail::catchResult<Status>(ErrorSite::ThemeRegisterVariant, [&] {
			return registerDevPreview<T>(debugName,
				std::function<void(AppService&, UiManager&)>(std::forward<Draw>(draw)), usesLocalTheme);
		});
	}

	/**
	 * @brief Visit previews of one reflected theme type in registration order.
	 *
	 * FLOWUI_CONFIG_DEV_MODE only. Each callback borrows the preview and its fields
	 * for the duration of the call. A complete visit succeeds. Visitor exceptions propagate.
	 *
	 * @par Example
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * std::size_t previewCount = 0;
	 * auto status = themes.visitDevPreviews(inspectedTheme.type,
	 *     [&previewCount](const FlowUi::ThemeManager::DevThemePreview& preview) {
	 *         if (preview.draw && !preview.debug_name.empty()) ++previewCount;
	 *     });
	 * if (!status) {
	 *     throw FlowUi::FlowUiException(status.error());
	 * }
	 * #endif
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	template <typename Visitor>
	[[nodiscard]] Status visitDevPreviews(devSystems::tooling::DevTypeId theme_type, Visitor&& visitor) const {
		for (const auto& preview : dev_previews_)
			if (preview.theme_type == theme_type)
				visitor(preview.scene);
		return {};
	}
	/** @brief Borrowed reflected theme payloads; valid during visitation and until registry mutation. */
	struct DevThemePayloadView {
		/** Canonical numeric variant identity; spelling is display metadata. */
		ResourceKey variantKey{};
		/** @brief Reflected theme type identity. */
		devSystems::tooling::DevTypeId type = 0;
		/** @brief Borrowed theme type display name. */
		std::string_view typeName{};
		/** @brief Borrowed registered variant name. */
		std::string_view variant{};
		/** @brief Live payload; cast only through the matching reflected type. */
		const void* payload = nullptr;
		/** @brief Authored baseline payload before baked/runtime changes, when available. */
		const void* authored = nullptr;
		/** @brief Startup baseline payload for change comparison, when available. */
		const void* startup = nullptr;
		/** @brief Payload size in bytes for type validation. */
		std::size_t payloadSize = 0;
		/** @brief Theme revision observed by this snapshot. */
		std::uint64_t revision = 0;
		/** @brief Whether this is the active variant of its type. */
		bool active = false;
	};
	/** @brief Synchronous observation callback; return false to stop visitation. Arguments are borrowed for the call. */
	using DevThemePayloadVisitor = bool (*)(void*, const DevThemePayloadView&) noexcept;
	/**
	 * @brief Copy a live theme into a new variant in FLOWUI_CONFIG_DEV_MODE.
	 *
	 * Use the type and source key from a catalogue view. The source remains unchanged.
	 * Reacquire borrowed views after mutation. Existing destinations, invalid keys,
	 * missing types or variants and an uninitialized manager return a failed Status.
	 *
	 * @par Example
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * constexpr FlowUi::ResourceKey destination{"custom"};
	 * auto status = themes.clone_dev_variant(
	 *     inspectedTheme.type, inspectedTheme.variantKey, destination);
	 * if (!status) {
	 *     throw FlowUi::FlowUiException(status.error());
	 * }
	 * #endif
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	[[nodiscard]] Status clone_dev_variant(devSystems::tooling::DevTypeId type, ResourceKey source,
										   ResourceKey destination) noexcept;
	/**
	 * @brief Activate a reflected variant in FLOWUI_CONFIG_DEV_MODE.
	 *
	 * Supply the type and key from a catalogue view. Check the returned Status for
	 * initialization or lookup failures and reacquire borrows after a selection change.
	 *
	 * @par Example
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * auto status = themes.set_dev_active_variant(
	 *     inspectedTheme.type, inspectedTheme.variantKey);
	 * if (!status) {
	 *     throw FlowUi::FlowUiException(status.error());
	 * }
	 * #endif
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2theme__manager "Theme Manager"
	 */
	[[nodiscard]] Status set_dev_active_variant(devSystems::tooling::DevTypeId type,
												ResourceKey variant) noexcept;
	/** @brief Read the theme catalogue revision. Available only with FLOWUI_CONFIG_DEV_MODE. */
	[[nodiscard]] std::uint64_t devRevision() const noexcept;
	/** @brief Return the number of currently published entries in this development catalogue. */
	[[nodiscard]] std::size_t devThemeCount() const noexcept;
	/** @brief Visit borrowed catalogue entries synchronously; return false when a visitor stops early. */
	bool visitDevCatalogueThemes(void* userData, DevThemePayloadVisitor visitor) const noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Append observation-only memory accounting to sink without transferring storage ownership. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
#endif

private:
	friend class detail::AppRuntime;
	friend class UiManager;
#if FLOWUI_CONFIG_DEV_MODE
	friend class devSystems::tooling::DevOverrideEngine;
	friend class devSystems::tooling::DevOverrideCapture;
	void setDevSchemaRegistry(devSystems::tooling::DevSchemaRegistry* registry) noexcept {
		devSchemaRegistry_ = registry;
	}
	bool visitDevThemePayloads(
		void* userData,
		DevThemePayloadVisitor visitor) const noexcept;
	devSystems::tooling::DevValueOperationStatus assignDevThemeField(
		devSystems::tooling::DevTypeId type,
		std::string_view variant,
		std::span<const devSystems::tooling::DevFieldOps* const> ownerPath,
		const devSystems::tooling::DevFieldOps& field,
		const void* source,
						ResourceKey variantKey = {}) noexcept;
	// Keep resource keys alive for assigned payloads and cloned startup baselines.
	[[nodiscard]] Result<std::string_view>
	retain_dev_resource_key(std::string_view key) const noexcept;
#endif

private:
	detail::storage::StorageBinding* storage_ = nullptr;
	std::unique_ptr<detail::manager_storage::ThemeStorageController> controller_{};
#if FLOWUI_CONFIG_DEV_MODE
	struct DevPreviewEntry {
		DevThemePreview scene{};
		devSystems::tooling::DevTypeId theme_type = 0;
	};
	std::vector<DevPreviewEntry> dev_previews_{};
	devSystems::tooling::DevSchemaRegistry* devSchemaRegistry_ = nullptr;
#endif
};

/** @} */

} // namespace FlowUi
