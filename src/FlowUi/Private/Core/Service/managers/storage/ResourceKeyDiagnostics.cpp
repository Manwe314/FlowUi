#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devMonitoringAndReporting/errors/DevError.hpp"
#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>
#endif
namespace FlowUi::detail::managerStorage {
#if FLOWUI_CONFIG_DEV_MODE
namespace {
struct ResourceSpellingPool {
	std::mutex mutex{};
	std::unordered_map<uint64_t, std::unique_ptr<const std::string>> names{};
	std::vector<std::unique_ptr<const std::string>> conflictingNames{};
	std::size_t bytes = 0;
	std::atomic<uint64_t> dropped{0};
};
[[nodiscard]] ResourceSpellingPool& spellingPool() {
	static ResourceSpellingPool pool{};
	return pool;
}
} // namespace
#endif
Status validateResourceKey(ResourceKey key) noexcept {
	if (!key)
		return unexpectedError(
			makeError(ErrorCode::InvalidResourceKey, ErrorSite::ResourceNormalizeKey));
#if FLOWUI_CONFIG_DEV_MODE
	try {
		auto& pool = spellingPool();
		std::scoped_lock lock(pool.mutex);
		const auto found = pool.names.find(key.value);
		if (!key.debugName.empty() && found != pool.names.end() && *found->second != key.debugName)
			return unexpectedError(makeError(ErrorCode::InvalidResourceKey,
											 ErrorSite::ResourceNormalizeKey, key.value));
	} catch (...) {
		// Diagnostic allocation and synchronization failures cannot alter resource resolution.
	}
#endif
	return {};
}
ResourceKey retainResourceKey(ResourceKey key) noexcept {
#if FLOWUI_CONFIG_DEV_MODE
	bool knownCollision = false;
	try {
		auto& pool = spellingPool();
		std::scoped_lock lock(pool.mutex);
		if (const auto found = pool.names.find(key.value); found != pool.names.end()) {
			if (key.debugName.empty() || key.debugName == *found->second) {
				key.debugName = *found->second;
			} else if (key.debugName.size() <= 8u * 1024u * 1024u - pool.bytes) {
				knownCollision = true;
				auto conflictingName = std::make_unique<const std::string>(key.debugName);
				const auto stable = std::string_view(*conflictingName);
				pool.conflictingNames.emplace_back(std::move(conflictingName));
				pool.bytes += stable.size();
				key.debugName = stable;
			} else {
				key.debugName = {};
				pool.dropped.fetch_add(1, std::memory_order_relaxed);
				key.value =
					0; // A known collision must never become an apparent hit when text is lost.
			}
		} else if (!key.debugName.empty() &&
				   key.debugName.size() <= 8u * 1024u * 1024u - pool.bytes) {
			auto ownedName = std::make_unique<const std::string>(key.debugName);
			const auto stable = std::string_view(*ownedName);
			pool.names.emplace(key.value, std::move(ownedName));
			pool.bytes += stable.size();
			key.debugName = stable;
		} else {
			if (!key.debugName.empty())
				pool.dropped.fetch_add(1, std::memory_order_relaxed);
			key.debugName = {};
		}
	} catch (...) {
		spellingPool().dropped.fetch_add(1, std::memory_order_relaxed);
		key.debugName = {};
		if (knownCollision)
			key.value = 0;
	}
#endif
	return key;
}
uint64_t droppedResourceSpellings() noexcept {
#if FLOWUI_CONFIG_DEV_MODE
	return spellingPool().dropped.load(std::memory_order_relaxed);
#else
	return 0;
#endif
}
void captureResourceRequestFailure(FlowUiError error, ResourceKey key,
								   std::string_view qualifiers) noexcept {
#if FLOWUI_CONFIG_DEV_MODE
	(void)devSystems::recordGlobalDevResourceRequest(error, key, qualifiers);
#else
	static_cast<void>(error);
	static_cast<void>(key);
	static_cast<void>(qualifiers);
#endif
}
void reportResourceRequestFailure(const ErrorEventView& event, ResourceKey key,
								  std::string_view qualifiers) noexcept {
#if FLOWUI_CONFIG_DEV_MODE
	const auto occurrence =
		devSystems::recordGlobalDevResourceRequest(event.error, key, qualifiers);
	detail::reportErrorEvent(event, __FILE__, __func__, __LINE__, 0u, occurrence);
#else
	static_cast<void>(key);
	static_cast<void>(qualifiers);
	detail::reportErrorEvent(event);
#endif
}

} // namespace FlowUi::detail::managerStorage
