#pragma once
#include "FlowUi/Private/Core/Runtime/memory/capacity/InitialMemoryCapacity.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <span>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <vector>

#include "FlowUi/Private/Core/Service/utility/TypeOperations.hpp"
#include "FlowUi/Private/Core/Runtime/memory/AlignedRecord.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageRecordAccess.hpp"
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorCodeTypes.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorSites.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorValue.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Exception.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devTooling/schema/DevSchemaTypes.hpp"
#endif

namespace FlowUi::devSystems { class MemorySampleSink; }
namespace FlowUi::detail::manager_storage {

#if FLOWUI_CONFIG_DEV_MODE
/* Typed baseline storage preserves owning fields and their alignment. */
struct DevThemeBaseline {
	virtual ~DevThemeBaseline() = default;
	[[nodiscard]] virtual const void* payload() const noexcept = 0;
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** Size of the allocated baseline wrapper and its inline theme value. */
	[[nodiscard]] virtual size_t devOwnedBytes() const noexcept = 0;
#endif
};
template <typename T>
struct DevTypedThemeBaseline final : DevThemeBaseline {
	T value;
	explicit DevTypedThemeBaseline(const T& source) : value(source) {}
	[[nodiscard]] const void* payload() const noexcept override { return &value; }
#if FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	[[nodiscard]] size_t devOwnedBytes() const noexcept override {
		return sizeof(DevTypedThemeBaseline);
	}
#endif
};
#endif

struct ThemeVariantRegistrationRecord {
	storage::ManagerRecordHandle handle{};
	storage::ResourceKey resourceKey{};
#if FLOWUI_CONFIG_DEV_MODE
	ResourceKey variantKey{};
#endif
#if FLOWUI_CONFIG_DEV_MODE
	std::unique_ptr<DevThemeBaseline> authored{};
	std::unique_ptr<DevThemeBaseline> startup{};
#endif
};

class ThemeStorageController;

struct TypeRegistrationRecord {
	uint64_t typeHash = 0;
#if FLOWUI_CONFIG_DEV_MODE
	storage::ManagerRecordHandle (*clone_variant)(ThemeStorageController&, ResourceKey,
												  ResourceKey) = nullptr;
#endif
	storage::StringId typeNameId = 0;
	uint64_t activeVariantNameId = 0;
	std::unordered_map<uint64_t, ThemeVariantRegistrationRecord> variants{};
};

struct StagedThemeMutation {
	uint64_t typeHash = 0;
	uint64_t variantNameId = 0;
	std::function<void(void* payload)> mutator = nullptr;
};

class ThemeStorageController {
public:
	ThemeStorageController() = default;
	~ThemeStorageController() = default;

	ThemeStorageController(const ThemeStorageController&) = delete;
	ThemeStorageController& operator=(const ThemeStorageController&) = delete;

	void init(storage::StorageBinding& storage);
	void shutdown() noexcept;

	template <typename T>
	storage::ManagerRecordHandle registerThemeVariant(ResourceKey variantKey, T themeData,
													  bool makeActive
#if FLOWUI_CONFIG_DEV_MODE
													  ,
													  const T* authored = nullptr
#endif
	) {
		std::lock_guard<std::mutex> lock(mutex_);
		if (!storage_) {
			throw FlowUiException(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ThemeRegisterVariant));
		}

		const uint64_t variantNameId = variantKey.value;
		const uint64_t typeHash = detail::typeHash<T>();
#if FLOWUI_CONFIG_DEV_MODE
		variantKey =
			managerStorage::retainResourceKey(variantKey.withDomain(ResourceDomain::Theme));
		const storage::StringId typeNameId =
			storage::StorageRecordAccess{*storage_}.intern(detail::typeToken<T>());
#else
		const storage::StringId typeNameId = 0;
#endif
		const storage::ResourceKey key = makeThemeResourceKey(typeHash, variantNameId);

		auto [type_iterator, new_type] = typeRegistry_.try_emplace(typeHash);
		struct TypeRegistrationRollback {
			std::unordered_map<uint64_t, TypeRegistrationRecord>& registry;
			uint64_t hash;
			bool removeOnFailure;
			~TypeRegistrationRollback() noexcept {
				if (removeOnFailure) registry.erase(hash);
			}
		} typeRollback{typeRegistry_, typeHash, new_type};
		TypeRegistrationRecord& typeRecord = type_iterator->second;
		if (new_type)
			::FlowUi::detail::reserve_initial_capacity(
				typeRecord.variants,
				storage::StorageRecordAccess{*storage_}.initial_memory_capacity(
					FlowUi::detail::InitialCapacityTarget::themes_variants));
		typeRecord.typeHash = typeHash;
		typeRecord.typeNameId = typeNameId;
#if FLOWUI_CONFIG_DEV_MODE
		typeRecord.clone_variant = [](ThemeStorageController& controller, ResourceKey source,
									  ResourceKey destination) {
			const T* payload = controller.getThemeVariant<T>(source.value);
			if (!payload)
				return storage::ManagerRecordHandle{};
			return controller.registerThemeVariant<T>(destination, *payload, false);
		};
#endif

#if FLOWUI_CONFIG_DEV_MODE
		auto authored_baseline =
			std::make_unique<DevTypedThemeBaseline<T>>(authored ? *authored : themeData);
		auto startup_baseline = std::make_unique<DevTypedThemeBaseline<T>>(themeData);
#endif
		auto existingIt = typeRecord.variants.find(variantNameId);
		if (existingIt != typeRecord.variants.end()) {
			void* rawRecord = storage::StorageRecordAccess{*storage_}.managerRecordData(
				existingIt->second.handle, storage::ResourceKind::UiTheme);
			auto* header = reinterpret_cast<storage::ThemeRecordHeader*>(rawRecord);
			auto* payload = reinterpret_cast<T*>(header->payload());
			// Validate phase/revision before user assignment can change the live payload.
			// A throwing assignment may partially mutate it, so invalidate readers first.
			storage::StorageRecordAccess{*storage_}.noteManagerMutation(InvalidWindowId);
			header->revision++;
			*payload = std::move(themeData);
#if FLOWUI_CONFIG_DEV_MODE
			existingIt->second.authored = std::move(authored_baseline);
			existingIt->second.startup = std::move(startup_baseline);
#endif

			if (makeActive || typeRecord.activeVariantNameId == 0) {
				typeRecord.activeVariantNameId = variantNameId;
			}
			typeRollback.removeOnFailure = false;
			return existingIt->second.handle;
		}

		constexpr auto layout = storage::typedRecordLayout<storage::ThemeRecordHeader, T>;

		struct ContextPayload {
			T data;
			storage::StringId typeName;
			uint64_t variantName;
			uint64_t typeHash;
		};

		auto contextData = std::make_unique<ContextPayload>(ContextPayload{
			.data = std::move(themeData),
			.typeName = typeNameId,
			.variantName = variantNameId,
			.typeHash = typeHash,
		});

		storage::ManagerRecordDesc desc{};
		desc.key = key;
		desc.kind = storage::ResourceKind::UiTheme;
		desc.bytes = layout.allocationBytes;
		desc.alignment = layout.allocationAlignment;
		#if FLOWUI_CONFIG_DEV_MODE
		desc.debugName = storage::StorageRecordAccess{*storage_}.intern(variantKey.debugName);
#endif
		desc.userData = contextData.get();

		desc.construct = [](void* destination, void* userData) {
			auto* ctx = reinterpret_cast<ContextPayload*>(userData);
			auto* header = storage::constructAlignedRecord<storage::ThemeRecordHeader, T>(
				destination, storage::typedRecordLayout<storage::ThemeRecordHeader, T>,
				std::move(ctx->data));
			header->typeHash = ctx->typeHash;
			header->typeNameId = ctx->typeName;
			header->variantNameId = ctx->variantName;
			header->dataSize = sizeof(T);
			header->alignment = alignof(T);
			header->payloadOffset =
				storage::typedRecordLayout<storage::ThemeRecordHeader, T>.payloadOffset;
			header->revision = 1;

			header->copyConstruct = [](void* dest, const void* src) {
				new (dest) T(*reinterpret_cast<const T*>(src));
			};
			header->destroy = [](void* object) noexcept {
				reinterpret_cast<T*>(object)->~T();
			};
		};

		desc.destroy = [](void* object) noexcept {
			storage::destroyAlignedRecord<storage::ThemeRecordHeader, T>(
				object, storage::typedRecordLayout<storage::ThemeRecordHeader, T>);
		};

		// Allocate the registry node before acquiring a storage-owned payload.
		// Publishing the prepared record below only moves nonthrowing handles/owners.
		auto variantIterator = typeRecord.variants.try_emplace(variantNameId).first;
		storage::ManagerRecordHandle handle{};
		try {
			handle = storage::StorageRecordAccess{*storage_}.createManagerRecord(desc);
		} catch (...) {
			typeRecord.variants.erase(variantIterator);
			throw;
		}
		variantIterator->second = ThemeVariantRegistrationRecord{
			.handle = handle,
			.resourceKey = key,
#if FLOWUI_CONFIG_DEV_MODE
			.variantKey = variantKey,
			.authored = std::move(authored_baseline),
			.startup = std::move(startup_baseline),
#endif
		};

		if (makeActive || typeRecord.activeVariantNameId == 0) {
			typeRecord.activeVariantNameId = variantNameId;
		}
		typeRollback.removeOnFailure = false;

		return handle;
	}

	template <typename T>
	[[nodiscard]] bool hasThemeType() const {
		std::lock_guard<std::mutex> lock(mutex_);
		return typeRegistry_.contains(detail::typeHash<T>());
	}

	template <typename T>
	bool setActiveVariant(uint64_t variantNameId) {
		std::lock_guard<std::mutex> lock(mutex_);
		const uint64_t typeHash = detail::typeHash<T>();

		auto it = typeRegistry_.find(typeHash);
		if (it == typeRegistry_.end()) return false;

		auto varIt = it->second.variants.find(variantNameId);
		if (varIt == it->second.variants.end()) return false;

		storage::StorageRecordAccess{*storage_}.noteManagerMutation(InvalidWindowId);
		it->second.activeVariantNameId = variantNameId;
		return true;
	}

	template <typename T>
	[[nodiscard]] const T* getActiveThemeVariant() const {
		std::lock_guard<std::mutex> lock(mutex_);
		const uint64_t typeHash = detail::typeHash<T>();

		auto it = typeRegistry_.find(typeHash);
		if (it == typeRegistry_.end() || it->second.activeVariantNameId == 0) return nullptr;

		auto varIt = it->second.variants.find(it->second.activeVariantNameId);
		if (varIt == it->second.variants.end()) return nullptr;

		const storage::StorageRecordAccess recordStorage{*storage_};
		const void* rawRecord =
			recordStorage.managerRecordData(varIt->second.handle, storage::ResourceKind::UiTheme);
		if (!rawRecord) return nullptr;

		const auto* header = reinterpret_cast<const storage::ThemeRecordHeader*>(rawRecord);
		return reinterpret_cast<const T*>(header->payload());
	}

	template <typename T>
	[[nodiscard]] const T* getThemeVariant(uint64_t variantNameId) const {
		std::lock_guard<std::mutex> lock(mutex_);
		const uint64_t typeHash = detail::typeHash<T>();

		auto it = typeRegistry_.find(typeHash);
		if (it == typeRegistry_.end()) return nullptr;

		auto varIt = it->second.variants.find(variantNameId);
		if (varIt == it->second.variants.end()) return nullptr;

		const storage::StorageRecordAccess recordStorage{*storage_};
		const void* rawRecord =
			recordStorage.managerRecordData(varIt->second.handle, storage::ResourceKind::UiTheme);
		if (!rawRecord) return nullptr;

		const auto* header = reinterpret_cast<const storage::ThemeRecordHeader*>(rawRecord);
		return reinterpret_cast<const T*>(header->payload());
	}

	template <typename T>
	bool queueThemeMutation(uint64_t variantNameId, std::function<void(T&)> mutator) {
		std::lock_guard<std::mutex> lock(mutex_);
		const uint64_t typeHash = detail::typeHash<T>();
		const auto typeIt = typeRegistry_.find(typeHash);
		if (typeIt == typeRegistry_.end() || !typeIt->second.variants.contains(variantNameId)) return false;

		stagedMutations_.push_back(StagedThemeMutation{
			.typeHash = typeHash,
			.variantNameId = variantNameId,
			.mutator = [userMutator = std::move(mutator)](void* rawPayload) {
				userMutator(*reinterpret_cast<T*>(rawPayload));
			}
		});
		return true;
	}

	template <typename T>
	bool queueActiveThemeMutation(std::function<void(T&)> mutator) {
		std::lock_guard<std::mutex> lock(mutex_);
		const uint64_t typeHash = detail::typeHash<T>();

		auto it = typeRegistry_.find(typeHash);
		if (it == typeRegistry_.end() || it->second.activeVariantNameId == 0) return false;

		stagedMutations_.push_back(StagedThemeMutation{
			.typeHash = typeHash,
			.variantNameId = it->second.activeVariantNameId,
			.mutator = [userMutator = std::move(mutator)](void* rawPayload) {
				userMutator(*reinterpret_cast<T*>(rawPayload));
			}
		});
		return true;
	}

	void applyStagedMutations();
#if FLOWUI_CONFIG_DEV_MODE
	struct DevPayloadView {
		/** Canonical numeric variant identity; spelling is display metadata. */
		ResourceKey variantKey{};
		std::uint64_t type = 0;
		std::string_view typeName{};
		std::string_view variant{};
		const void* payload = nullptr;
		const void* authored = nullptr;
		const void* startup = nullptr;
		std::size_t payloadSize = 0;
		std::uint64_t revision = 0;
		bool active = false;
	};
	using DevPayloadVisitor = bool (*)(void*, const DevPayloadView&) noexcept;

	/* Clone a registered variant without replacing an existing destination. */
	[[nodiscard]] bool clone_dev_variant(std::uint64_t type, ResourceKey source,
										 ResourceKey destination);
	/* Select an existing variant through its reflected type. */
	[[nodiscard]] bool set_dev_active_variant(std::uint64_t type, ResourceKey variant) noexcept;
	bool visitDevPayloads(void* userData, DevPayloadVisitor visitor) const noexcept;
	[[nodiscard]] std::size_t devPayloadCount() const noexcept;
	devSystems::tooling::DevValueOperationStatus assignDevField(
		std::uint64_t type,
		std::string_view variant,
		std::span<const devSystems::tooling::DevFieldOps* const> ownerPath,
		const devSystems::tooling::DevFieldOps& field,
		const void* source,
				   ResourceKey variantKey = {}) noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	void appendDevMemorySamples(::FlowUi::devSystems::MemorySampleSink& sink) const noexcept;
#endif

private:
	storage::ResourceKey makeThemeResourceKey(uint64_t typeHash, uint64_t variantNameId) const;

private:
	storage::StorageBinding* storage_ = nullptr;
	mutable std::mutex mutex_{};
	std::unordered_map<uint64_t, TypeRegistrationRecord> typeRegistry_{};
	std::vector<StagedThemeMutation> stagedMutations_{};
};

} // namespace FlowUi::detail::manager_storage
