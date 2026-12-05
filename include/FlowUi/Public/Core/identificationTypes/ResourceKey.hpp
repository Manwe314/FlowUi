#pragma once

#include <cstddef>
#include <cstdint>
#include <string_view>
#include "FlowUi/Public/Core/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/identificationTypes/WindowId.hpp"

namespace FlowUi {
/** Logical namespace supplied by the receiving resource manager. */
enum class ResourceDomain : unsigned char {
    Auto = 0,
	Image,
	Icon,
	Font,
	Ui,
	InputField,
	Viewport,
	Development,
	Internal,
	Theme,
	AppAction,
	UiAction,
	Shortcut,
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
 * Portable logical selector. Only name bytes determine value; domain/window qualify resolution.
 * Literals hash during constant evaluation; runtime text explicitly uses fromName(). Empty names
 * and unsupported import versions are invalid. Literal arrays exclude only their final terminator;
 * embedded NULs remain significant. Production uses hash-only lookup with residual 64-bit collision
 * risk. Development checks supplied spellings against retained spellings. Equality ignores text.
 * Runtime diagnostic text is borrowed for the call; retained manager values adopt stable copies.
 * Raw imports require the current format and imply neither a spelling nor resource membership.
 */
struct ResourceKey {
    /** Name token; zero is invalid. Never a storage slot or a resolved face ID. */
	std::uint64_t value = 0;
#if FLOW_UI_DEV_MODE
	/** Borrowed exact spelling, absent in production. */
	std::string_view debugName{};
#endif
	/** Zero selects the receiving manager's natural window scope. */
	WindowId window = InvalidWindowId;
	/** Auto selects the receiving manager's namespace. */
	ResourceDomain domain = ResourceDomain::Auto;
	/** Construct an invalid selector. */
	constexpr ResourceKey() noexcept = default;
	/** Hash a literal at compile time, without declaring or looking up a resource. */
	template <std::size_t extent>
	consteval ResourceKey(const char (&name)[extent]) noexcept
		: value(detail::resourceIdentity::hashName(std::string_view{name, extent - 1u}))
#if FLOW_UI_DEV_MODE
		  ,
		  debugName(name, extent - 1u)
#endif
	{
	}
	/** Hash runtime bytes once. Retain the result to avoid repeating construction. */
	[[nodiscard]] static constexpr ResourceKey fromName(std::string_view name) noexcept {
		ResourceKey key{};
		key.value = detail::resourceIdentity::hashName(name);
#if FLOW_UI_DEV_MODE
		key.debugName = name;
#endif
		return key;
	}
	/** Import a numeric token with an explicitly supported format. */
	[[nodiscard]] static constexpr ResourceKey fromValue(std::uint64_t token,
														 std::uint32_t formatVersion) noexcept {
		ResourceKey key{};
		key.value = formatVersion == ResourceKeyFormatVersion ? token : 0;
		return key;
	}
	/** Change only domain attribution. */
	[[nodiscard]] constexpr ResourceKey withDomain(ResourceDomain selectedDomain) const noexcept {
		auto key = *this;
		key.domain = selectedDomain;
		return key;
	}
	/** Change only window attribution. */
	[[nodiscard]] constexpr ResourceKey inWindow(WindowId selectedWindow) const noexcept {
		auto key = *this;
		key.window = selectedWindow;
		return key;
	}
	/** Test numeric validity without probing membership. */
	[[nodiscard]] constexpr explicit operator bool() const noexcept { return value != 0; }
	/** Compare full selectors, excluding diagnostic text. */
	[[nodiscard]] friend constexpr bool operator==(const ResourceKey& first,
												   const ResourceKey& second) noexcept {
		return first.value == second.value && first.domain == second.domain &&
			   first.window == second.window;
	}
};
/** Container hash for a fully qualified selector; name construction remains independent. */
struct ResourceKeyHash {
	/** Hash numeric metadata without reading spelling bytes. */
	[[nodiscard]] constexpr std::size_t operator()(ResourceKey key) const noexcept {
		auto value = key.value;
		value ^= static_cast<std::uint64_t>(key.domain) + 0x9e3779b97f4a7c15ull + (value << 6u) +
				 (value >> 2u);
		value ^= key.window + 0x9e3779b97f4a7c15ull + (value << 6u) + (value >> 2u);
		return static_cast<std::size_t>(value);
	}
};
} // namespace FlowUi
