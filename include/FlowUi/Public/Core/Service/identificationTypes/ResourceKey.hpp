#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"

namespace FlowUi {
/** @brief Namespace used to resolve a resource token.
 *
 * Auto adopts the receiving manager's domain. An explicit domain must match.
 * App-wide resources require InvalidWindowId. A window-local lookup accepts
 * its own window or infers that window from InvalidWindowId. */
enum class ResourceDomain : unsigned char {
    Auto = 0, /**< Infer the namespace at lookup. */
	Image, /**< App-wide image asset. */
	Icon, /**< App-wide SVG document. */
	Font, /**< App-wide font family. */
	Ui, /**< UI layout identity. */
	InputField, /**< Text field in the receiving window. */
	Viewport, /**< Producer in the receiving window. */
	Development, /**< Reserved for developer tooling. */
	Internal, /**< Reserved for implementation-owned resources. */
	Theme, /**< App-wide theme variant. */
	AppAction, /**< App-wide application action binding. */
	UiAction, /**< App-wide name for a UI action recipe. */
	Shortcut, /**< Shortcut registration in the receiving window. */
};
/** Version of persisted FNV-1a 64-bit resource name tokens. */
inline constexpr std::uint32_t ResourceKeyFormatVersion = 1u;
namespace detail::resourceIdentity {
/** Hash every unsigned byte, including embedded NULs. Empty is invalid. */
[[nodiscard]] constexpr std::uint64_t hashName(std::string_view name) noexcept {
	if (name.empty())
		return 0;
	std::uint64_t value = 14695981039346656037ull;
	for (const char character : name) {
		value ^= static_cast<unsigned char>(character);
		value *= 1099511628211ull;
	}
	return value == 0 ? 1 : value;
}
} // namespace detail::resourceIdentity
/**
 * @brief Logical resource selector qualified by domain and window.
 *
 * Only name bytes determine the numeric token.
 * Literals hash during constant evaluation. Use fromName() for runtime text.
 * Empty names and unsupported import versions are invalid. Literal arrays
 * exclude only their final terminator. Embedded NULs remain significant. Production uses hash-only lookup with residual 64-bit collision
 * risk. Development checks supplied spellings against retained spellings. Equality ignores text.
 * Copies of a key share the borrowed diagnostic spelling in development builds.
 * Keep that storage valid whenever passing the key to a manager.
 * Raw imports require the current format and imply neither a spelling nor resource membership.
 */
struct ResourceKey {
    /** Name token; zero is invalid. Never a storage slot or a resolved face ID. */
	std::uint64_t value = 0;
#if FLOWUI_CONFIG_DEV_MODE
	/** Borrowed exact spelling, absent in production. */
	std::string_view debugName{};
#endif
	/** Zero selects the receiving manager's natural window scope. */
	WindowId window = InvalidWindowId;
	/** Auto selects the receiving manager's namespace. */
	ResourceDomain domain = ResourceDomain::Auto;
	/** Construct an invalid selector. */
	constexpr ResourceKey() noexcept = default;
	/** @brief Hash a literal at compile time, without declaring or looking up a resource. */
	template <std::size_t extent>
	consteval ResourceKey(const char (&name)[extent]) noexcept
		: value(detail::resourceIdentity::hashName(std::string_view{name, extent - 1u}))
#if FLOWUI_CONFIG_DEV_MODE
		  ,
		  debugName(name, extent - 1u)
#endif
	{
	}
	/** @brief Hash runtime bytes once. Empty input yields an invalid key.
	 * In development builds debugName borrows name. Keep the bytes alive and unchanged
	 * through the last use of every copy, or persist the token and use fromValue(). */
	[[nodiscard]] static constexpr ResourceKey fromName(std::string_view name) noexcept {
		ResourceKey key{};
		key.value = detail::resourceIdentity::hashName(name);
#if FLOWUI_CONFIG_DEV_MODE
		key.debugName = name;
#endif
		return key;
	}
	/** @brief Import a token without a spelling or a membership check.
	 * Zero or a format other than ResourceKeyFormatVersion yields an invalid selector. */
	[[nodiscard]] static constexpr ResourceKey fromValue(std::uint64_t token,
														 std::uint32_t formatVersion) noexcept {
		ResourceKey key{};
		key.value = formatVersion == ResourceKeyFormatVersion ? token : 0;
		return key;
	}
	/** @brief Change only domain attribution. */
	[[nodiscard]] constexpr ResourceKey withDomain(ResourceDomain selectedDomain) const noexcept {
		auto key = *this;
		key.domain = selectedDomain;
		return key;
	}
	/** @brief Change only window attribution. */
	[[nodiscard]] constexpr ResourceKey inWindow(WindowId selectedWindow) const noexcept {
		auto key = *this;
		key.window = selectedWindow;
		return key;
	}
	/** @brief Test numeric validity without probing membership. */
	[[nodiscard]] constexpr explicit operator bool() const noexcept { return value != 0; }
	/** @brief Compare full selectors, excluding diagnostic text. */
	[[nodiscard]] friend constexpr bool operator==(const ResourceKey& first,
												   const ResourceKey& second) noexcept {
		return first.value == second.value && first.domain == second.domain &&
			   first.window == second.window;
	}
};
/** @brief Container hash for a fully qualified selector; name construction remains independent. */
struct ResourceKeyHash {
	/** @brief Hash numeric metadata without reading spelling bytes. */
	[[nodiscard]] constexpr std::size_t operator()(ResourceKey key) const noexcept {
		auto value = key.value;
		value ^= static_cast<std::uint64_t>(key.domain) + 0x9e3779b97f4a7c15ull + (value << 6u) +
				 (value >> 2u);
		value ^= key.window + 0x9e3779b97f4a7c15ull + (value << 6u) + (value >> 2u);
		return static_cast<std::size_t>(value);
	}
};
} // namespace FlowUi
