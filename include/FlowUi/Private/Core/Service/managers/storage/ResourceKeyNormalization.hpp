#pragma once
#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"
namespace FlowUi::detail::managerStorage {
enum class ResourceScope : unsigned char { AppShared = 0, WindowLocal };
[[nodiscard]] constexpr storage::ResourceDomain internalDomain(ResourceDomain domain) noexcept {
	switch (domain) {
	case ResourceDomain::Image:
		return storage::ResourceDomain::Image;
	case ResourceDomain::Icon:
		return storage::ResourceDomain::Icon;
	case ResourceDomain::Font:
		return storage::ResourceDomain::Font;
	case ResourceDomain::Viewport:
		return storage::ResourceDomain::Viewport;
	case ResourceDomain::Ui:
		return storage::ResourceDomain::Layout;
	case ResourceDomain::InputField:
		return storage::ResourceDomain::Input;
	case ResourceDomain::Development:
		return storage::ResourceDomain::Development;
	case ResourceDomain::Theme:
		return storage::ResourceDomain::Theme;
	case ResourceDomain::AppAction:
		return storage::ResourceDomain::AppAction;
	case ResourceDomain::UiAction:
		return storage::ResourceDomain::UiAction;
	case ResourceDomain::Shortcut:
		return storage::ResourceDomain::Shortcut;
	default:
		return storage::ResourceDomain::Internal;
	}
}
/** Normalize numeric qualifiers, without interning or searching resource membership. */
[[nodiscard]] inline Result<storage::ResourceKey>
normalizeResourceKey(ResourceKey key, ResourceDomain managerDomain, ResourceScope scope,
					 WindowId owningWindow = InvalidWindowId) noexcept {
	if (!key || managerDomain == ResourceDomain::Auto || managerDomain > ResourceDomain::Shortcut)
		return unexpectedError(
			makeError(ErrorCode::InvalidResourceKey, ErrorSite::ResourceNormalizeKey));
	if (key.domain == ResourceDomain::Auto)
		key.domain = managerDomain;
	if (key.domain != managerDomain)
		return unexpectedError(
			makeError(ErrorCode::ResourceKindMismatch, ErrorSite::ResourceNormalizeKey, key.value));
	if (scope == ResourceScope::AppShared) {
		if (key.window != InvalidWindowId)
			return unexpectedError(makeError(ErrorCode::ResourceWindowMismatch,
											 ErrorSite::ResourceNormalizeKey, key.window,
											 InvalidWindowId));
	} else {
		if (owningWindow == InvalidWindowId)
			return unexpectedError(
				makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ResourceNormalizeKey));
		if (key.window == InvalidWindowId)
			key.window = owningWindow;
		if (key.window != owningWindow)
			return unexpectedError(makeError(ErrorCode::ResourceWindowMismatch,
											 ErrorSite::ResourceNormalizeKey, key.window,
											 owningWindow));
	}
	const auto validated = validateResourceKey(key);
	if (!validated) {
		captureResourceRequestFailure(validated.error(), key);
		return unexpectedError(validated.error());
	}
	return storage::ResourceKey{
		.domain = internalDomain(key.domain), .name = key.value, .window = key.window};
}
}
