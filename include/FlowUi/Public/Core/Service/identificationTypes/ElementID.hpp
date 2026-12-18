#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <type_traits>

#if defined(__has_include)
#if __has_include(<source_location>)
#include <source_location>
#if defined(__cpp_lib_source_location) && (__cpp_lib_source_location >= 201907L)
#define FLOWUI_ELEMENT_ID_HAS_STD_SOURCE_LOCATION 1
#endif
#endif
#endif

#include "FlowUi/Private/Core/UserInterface/elementSystem/ElementIdentity.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ElementIDTypes.hpp"

namespace FlowUi {

/** Stable semantic parent used for top-level local elements in every window. */
inline constexpr FlowElementID RootFlowScopeID{
	.value = detail::identity_hash::compose(detail::element_id::kRootFlowScopeDomain),
#if FLOWUI_CONFIG_DEV_MODE
	.debugName = {},
#endif
};

/** @brief Compile-time prehashed local name accepted by the typed element builder. */
struct LocalElementName {
	/** Prehashed identity token; zero is invalid. */
	uint64_t token = 0;
#if FLOWUI_CONFIG_DEV_MODE
	/** Borrowed authored label retained in developer builds; backing storage must outlive its uses. */
	std::string_view debugName{};
#endif

	/**
	 * Construct an invalid local-name token.
	 * @see LocalElementName for the literal constructor.
	 */
	constexpr LocalElementName() noexcept = default;

	/**
	 * @brief Hash an authored literal at compile time.
	 * Developer builds borrow the literal for diagnostics.
	 * @par Example
	 * @code{.cpp}
	 * constexpr FlowUi::LocalElementName absent{};
	 * constexpr FlowUi::LocalElementName saveButton{"toolbar/save"};
	 * static_assert(!absent);
	 * static_assert(static_cast<bool>(saveButton));
	 * @endcode
	 */
	template <std::size_t N>
	consteval LocalElementName(const char (&name)[N]) noexcept
		: token(detail::identity_hash::authoredNameToken(
			detail::element_id::kLocalElementDomain,
			detail::identity_hash::literalView(name)))
#if FLOWUI_CONFIG_DEV_MODE
		, debugName(detail::identity_hash::literalView(name))
#endif
	{}

	/**
	 * @brief Return whether the name has a nonzero token.
	 * @see LocalElementName for the literal constructor.
	 */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return token != 0;
	}

};

/** @brief Explicit runtime-hashed local name created with RuntimeName(). Developer
 * builds borrow the supplied string; keep its bytes alive while the name is used. */
struct RuntimeElementName {
	/** Prehashed identity token; zero is invalid. */
	uint64_t token = 0;
#if FLOWUI_CONFIG_DEV_MODE
	/** Borrowed authored label retained in developer builds; backing storage must outlive its uses. */
	std::string_view debugName{};
#endif

	/**
	 * @brief Return whether the name has a nonzero token.
	 * @see RuntimeName()
	 */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return token != 0;
	}
};

/** @brief Precomposed numeric/keyed local-name token. */
struct IndexedElementName {
	/** Prehashed identity token; zero is invalid. */
	uint64_t token = 0;
#if FLOWUI_CONFIG_DEV_MODE
	/** Borrowed authored label retained in developer builds; backing storage must outlive its uses. */
	std::string_view debugName{};
	/** Numeric index or key retained for developer inspection. */
	uint64_t index = 0;
#endif

	/**
	 * @brief Return whether the name has a nonzero token.
	 * @see Indexed() for positional and data-keyed names.
	 */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return token != 0;
	}

	/**
	 * @brief Compare hashed tokens, ignoring developer metadata.
	 * @see Indexed() for positional and data-keyed names.
	 */
	[[nodiscard]] friend constexpr bool operator==(IndexedElementName lhs,
												   IndexedElementName rhs) noexcept {
		return lhs.token == rhs.token;
	}
};

/** @brief Local positional ID sequence for compact, stable-order repeated UI. */
class IndexedElementIDSequence {
public:
	/**
	 * @brief Start a positional sequence for baseName at firstIndex. Use data keys instead when identity must
	 * survive reordering.
	 *
	 * @see IndexedIDs() for an example that resumes a sequence.
	 */
	constexpr explicit IndexedElementIDSequence(
		LocalElementName baseName,
		uint64_t firstIndex = 0) noexcept
		: baseName_(baseName), nextIndex_(firstIndex) {}

	/**
	 * @brief Return the next positional name and increment the local counter.
	 * @see IndexedIDs() for an example that resumes a sequence.
	 */
	[[nodiscard]] constexpr IndexedElementName next() noexcept;

	/**
	 * @brief Return the numeric index that next() will consume.
	 * @see IndexedIDs() for an example that resumes a sequence.
	 */
	[[nodiscard]] constexpr uint64_t nextIndex() const noexcept {
		return nextIndex_;
	}

private:
	LocalElementName baseName_{};
	uint64_t nextIndex_ = 0;
};

/** @brief Compile-time callsite token for an explicitly automatic element ID. */
struct AutoElementName {
	/** Prehashed identity token; zero is invalid. */
	uint64_t token = 0;
#if FLOWUI_CONFIG_DEV_MODE
	/** Borrowed source path captured in developer builds. */
	std::string_view fileName{};
	/** Source line captured in developer builds. */
	uint32_t line = 0;
	/** Source column captured in developer builds. */
	uint32_t column = 0;
#endif

	/**
	 * @brief Return whether the name has a nonzero token.
	 * @see AutoID()
	 */
	[[nodiscard]] constexpr explicit operator bool() const noexcept {
		return token != 0;
	}
};

/**
 * @brief Create a strong definition ID from a stable authored literal.
 * @par Example
 * @code{.cpp}
 * constexpr FlowUi::FlowDefinitionID definition = FlowUi::DefinitionID("example.editor");
 * @endcode
 */
template <std::size_t N>
[[nodiscard]] consteval FlowDefinitionID DefinitionID(const char (&name)[N]) noexcept {
	return FlowDefinitionID{detail::identity_hash::authoredNameToken(
		detail::element_id::kDefinitionDomain,
		detail::identity_hash::literalView(name))};
}

/** @brief Hash a runtime local name; an empty name produces an invalid token.
 * @param name UTF-8/name bytes; developer builds borrow this view.
 * @return Name token later combined with the current parent and definition.
 * @par Example
 * @code{.cpp}
 * std::string_view label = "toolbar/save";
 * const FlowUi::RuntimeElementName name = FlowUi::RuntimeName(label);
 * @endcode
 */
[[nodiscard]] constexpr RuntimeElementName RuntimeName(std::string_view name) noexcept {
	return RuntimeElementName{
		.token = detail::identity_hash::authoredNameToken(
			detail::element_id::kLocalElementDomain,
			name),
#if FLOWUI_CONFIG_DEV_MODE
		.debugName = name,
#endif
	};
}

/**
 * @brief Create a stable numeric positional local-name token.
 * @par Example
 * @code{.cpp}
 * constexpr FlowUi::LocalElementName row{"records/row"};
 * const auto positional = FlowUi::Indexed(row, 0);
 * const std::uint64_t recordKey = 42;
 * const auto keyed = FlowUi::Keyed(row, recordKey);
 * const bool same = positional == keyed;
 * @endcode
 */
[[nodiscard]] constexpr IndexedElementName Indexed(
	LocalElementName name,
	uint64_t index) noexcept {
	if (!name) return {};
	return IndexedElementName{
		.token = detail::identity_hash::compose(
			detail::element_id::kIndexedNameDomain,
			name.token,
			index),
#if FLOWUI_CONFIG_DEV_MODE
		.debugName = name.debugName,
		.index = index,
#endif
	};
}

/**
 * @brief Create a stable numeric data-keyed local-name token.
 * @see Indexed() for positional and data-keyed names.
 */
[[nodiscard]] constexpr IndexedElementName Keyed(
	LocalElementName name,
	uint64_t key) noexcept {
	return Indexed(name, key);
}

inline constexpr IndexedElementName IndexedElementIDSequence::next() noexcept {
	return Indexed(baseName_, nextIndex_++);
}

/**
 * @brief Create a local positional sequence; state follows sequence position.
 * @par Example
 * @code{.cpp}
 * FlowUi::IndexedElementIDSequence sequence{"records/row", 0};
 * const auto firstRow = sequence.next();
 * const auto secondRow = sequence.next();
 * const auto nextIndex = sequence.nextIndex();
 * auto continued = FlowUi::IndexedIDs("records/row", nextIndex);
 * @endcode
 */
[[nodiscard]] constexpr IndexedElementIDSequence IndexedIDs(
	LocalElementName baseName,
	uint64_t firstIndex = 0) noexcept {
	return IndexedElementIDSequence(baseName, firstIndex);
}

/** @brief Hash file, line, and column into an automatic callsite token. An empty
 * fileName returns an invalid token. Developer builds borrow fileName; do not
 * use the same callsite repeatedly under one parent without an index/key.
 * @par Example
 * @code{.cpp}
 * const auto automatic = FlowUi::AutoID();
 * constexpr auto explicitLocation = FlowUi::AutoIDAt("screens/editor.cpp", 120, 8);
 * @endcode
 */
[[nodiscard]] constexpr AutoElementName AutoIDAt(
	std::string_view fileName,
	uint32_t line,
	uint32_t column) noexcept {
	if (fileName.empty()) return {};
	return AutoElementName{
		.token = detail::identity_hash::compose(
			detail::element_id::kAutoElementDomain,
			detail::identity_hash::hashBytes(fileName),
			line,
			column),
#if FLOWUI_CONFIG_DEV_MODE
		.fileName = fileName,
		.line = line,
		.column = column,
#endif
	};
}

#if defined(FLOWUI_ELEMENT_ID_HAS_STD_SOURCE_LOCATION)
/**
 * @brief Capture the caller location as an automatic identity token.
 *
 * The constexpr default argument propagates the user's call site through
 * UiManager::createElement(). Use explicit identities in loops, where
 * repeated calls share the same source location.
 * @par Example
 * @code{.cpp}
 * const auto automatic = FlowUi::AutoID();
 * constexpr auto explicitLocation = FlowUi::AutoIDAt("screens/editor.cpp", 120, 8);
 * @endcode
 */
[[nodiscard]] constexpr AutoElementName AutoID(
	std::source_location location = std::source_location::current()) noexcept {
	return AutoIDAt(location.file_name(), location.line(), location.column());
}
#else
/**
 * @brief Capture the caller through compiler built-ins when source_location is unavailable.
 * The column defaults to zero. Repeated calls on one line need explicit identities.
 * @par Example
 * @code{.cpp}
 * const auto automatic = FlowUi::AutoID();
 * constexpr auto explicitLocation = FlowUi::AutoIDAt("screens/editor.cpp", 120, 8);
 * @endcode
 */
[[nodiscard]] constexpr AutoElementName AutoID(
	const char* fileName = __builtin_FILE(),
	uint32_t line = __builtin_LINE(),
	uint32_t column = 0) noexcept {
	return AutoIDAt(fileName ? std::string_view{fileName} : std::string_view{}, line, column);
}
#endif

/** @brief Hash a stable literal declaring one definition-owned semantic part.
 * Bind the declaration to an instance with PartID() or ElementBuildContext::part().
 * @see PartID() for local and global owner examples.
 */
template <std::size_t N>
[[nodiscard]] consteval FlowElementPart Part(const char (&name)[N]) noexcept {
	const std::string_view view = detail::identity_hash::literalView(name);
	return FlowElementPart{
		.token = detail::identity_hash::authoredNameToken(
			detail::element_id::kPartDeclarationDomain,
			view),
#if FLOWUI_CONFIG_DEV_MODE
		.debugName = view,
#endif
	};
}

/**
 * @brief Create a definition-scoped global element identity.
 *
 * The value is parent-independent but remains window-local when used as an
 * element address because WindowId is the outer storage/interaction scope.
 *
 * @par Example
 * @code{.cpp}
 * constexpr auto saveButton = FlowUi::Global<FlowUi::kButton>("toolbar/save");
 * constexpr auto sameButton = FlowUi::GlobalID<FlowUi::kButton>("toolbar/save");
 * static_assert(saveButton == sameButton);
 * @endcode
 */
template <auto& Element, std::size_t N>
	requires detail::element_id::HasIdentityDefinition<decltype(Element)>
[[nodiscard]] consteval GlobalFlowID Global(const char (&name)[N]) noexcept {
	const std::string_view view = detail::identity_hash::literalView(name);
	constexpr uint64_t definition =
		detail::element_id::definitionValue<decltype(Element)>();
	static_assert(definition != 0, "FlowUi global IDs require a nonzero definitionId.");
	return GlobalFlowID{
		.value = detail::identity_hash::compose(
			detail::element_id::kGlobalElementDomain,
			definition,
			detail::identity_hash::hashBytes(view)),
#if FLOWUI_CONFIG_DEV_MODE
		.debugName = view,
#endif
	};
}

/**
 * @brief Long-form alias for Global(), useful in declarations that emphasize identity.
 * @see Global()
 */
template <auto& Element, std::size_t N>
	requires detail::element_id::HasIdentityDefinition<decltype(Element)>
[[nodiscard]] consteval GlobalFlowID GlobalID(const char (&name)[N]) noexcept {
	return Global<Element>(name);
}

/** @brief Resolve a semantic part from its owner definition, local instance, and
 * declaration. Any invalid owner, declaration, or definition returns an invalid
 * part ID; the element argument supplies its type and is not retained.
 * @par Example
 * @code{.cpp}
 * constexpr auto label = FlowUi::Part("label");
 * const auto localPart = FlowUi::PartID(FlowUi::kButton, localOwner, label);
 * constexpr auto globalOwner = FlowUi::Global<FlowUi::kButton>("toolbar/save");
 * const auto globalPart = FlowUi::PartID(FlowUi::kButton, globalOwner, label);
 * @endcode
 */
template <typename OwnerElement>
	requires detail::element_id::HasIdentityDefinition<OwnerElement>
[[nodiscard]] constexpr FlowElementPartID PartID(
	const OwnerElement&,
	FlowElementID owner,
	FlowElementPart part) noexcept {
	const uint64_t definition = detail::element_id::definitionValue<OwnerElement>();
	if (!owner || !part || definition == 0) return {};
	return FlowElementPartID{
		.value = detail::identity_hash::compose(
			detail::element_id::kPartInstanceDomain,
			definition,
			owner.value,
			part.token),
#if FLOWUI_CONFIG_DEV_MODE
		.debugName = part.debugName,
#endif
	};
}

/** @brief Resolve a semantic part from a global owner using the same definition and
 * part hashing rules as the local overload. Invalid input returns an invalid ID.
 * @overload
 */
template <typename OwnerElement>
	requires detail::element_id::HasIdentityDefinition<OwnerElement>
[[nodiscard]] constexpr FlowElementPartID PartID(
	const OwnerElement& element,
	GlobalFlowID owner,
	FlowElementPart part) noexcept {
	if (!owner) return {};
	return PartID(
		element,
		FlowElementID{
			.value = owner.value,
#if FLOWUI_CONFIG_DEV_MODE
			.debugName = owner.debugName,
#endif
		},
		part);
}


/** @brief Deterministically fold a local Flow identity into Clay's 32-bit domain.
 * The result is a layout identifier, not a reversible encoding of the Flow ID.
 * @par Example
 * @code{.cpp}
 * const std::uint32_t localClayId = FlowUi::FlowIDToClayID(local);
 * const std::uint32_t globalClayId = FlowUi::FlowIDToClayID(global);
 * const std::uint32_t partClayId = FlowUi::FlowIDToClayID(part);
 * @endcode
 */
[[nodiscard]] constexpr uint32_t FlowIDToClayID(FlowElementID id) noexcept {
	return detail::element_id::toClayValue(id.value);
}

/**
 * @brief Fold a global Flow identity into the Clay layout identifier domain.
 * @overload
 */
[[nodiscard]] constexpr uint32_t FlowIDToClayID(GlobalFlowID id) noexcept {
	return detail::element_id::toClayValue(id.value);
}

/**
 * @brief Fold a resolved part identity into the Clay layout identifier domain.
 * @overload
 */
[[nodiscard]] constexpr uint32_t FlowIDToClayID(FlowElementPartID id) noexcept {
	return detail::element_id::toClayValue(id.value);
}

/** @brief Hash adapter for FlowDefinitionID; developer labels do not affect hashing. */
struct FlowDefinitionIDHash {
	/**
	 * @brief Return a container hash of the numeric identity.
	 * @see FlowDefinitionID for comparison and hashing.
	 */
	[[nodiscard]] constexpr std::size_t operator()(FlowDefinitionID id) const noexcept {
		return static_cast<std::size_t>(id.value);
	}
};

/** @brief Hash adapter for FlowElementID; developer labels do not affect hashing. */
struct FlowElementIDHash {
	/**
	 * @brief Return a container hash of the numeric identity.
	 * @see FlowElementID for comparison and hashing.
	 */
	[[nodiscard]] constexpr std::size_t operator()(FlowElementID id) const noexcept {
		return static_cast<std::size_t>(id.value);
	}
};

/** @brief Hash adapter for GlobalFlowID; developer labels do not affect hashing. */
struct GlobalFlowIDHash {
	/**
	 * @brief Return a container hash of the numeric identity.
	 * @see GlobalFlowID for comparison and hashing.
	 */
	[[nodiscard]] constexpr std::size_t operator()(GlobalFlowID id) const noexcept {
		return static_cast<std::size_t>(id.value);
	}
};

/** @brief Hash adapter for FlowElementPartID; developer labels do not affect hashing. */
struct FlowElementPartIDHash {
	/**
	 * @brief Return a container hash of the numeric identity.
	 * @see FlowElementPartID for comparison and hashing.
	 */
	[[nodiscard]] constexpr std::size_t operator()(FlowElementPartID id) const noexcept {
		return static_cast<std::size_t>(id.value);
	}
};

static_assert(std::is_trivially_copyable_v<FlowDefinitionID>);
static_assert(std::is_trivially_copyable_v<FlowElementID>);
static_assert(std::is_trivially_copyable_v<GlobalFlowID>);
static_assert(std::is_trivially_copyable_v<FlowElementPart>);
static_assert(std::is_trivially_copyable_v<FlowElementPartID>);
static_assert(std::is_trivially_copyable_v<LocalElementName>);
static_assert(std::is_trivially_copyable_v<RuntimeElementName>);
static_assert(std::is_trivially_copyable_v<IndexedElementName>);
static_assert(std::is_trivially_copyable_v<IndexedElementIDSequence>);
static_assert(std::is_trivially_copyable_v<AutoElementName>);

#if !FLOWUI_CONFIG_DEV_MODE
static_assert(sizeof(FlowDefinitionID) == sizeof(uint64_t));
static_assert(sizeof(FlowElementID) == sizeof(uint64_t));
static_assert(sizeof(GlobalFlowID) == sizeof(uint64_t));
static_assert(sizeof(FlowElementPart) == sizeof(uint64_t));
static_assert(sizeof(FlowElementPartID) == sizeof(uint64_t));
static_assert(sizeof(LocalElementName) == sizeof(uint64_t));
static_assert(sizeof(RuntimeElementName) == sizeof(uint64_t));
static_assert(sizeof(IndexedElementName) == sizeof(uint64_t));
static_assert(sizeof(IndexedElementIDSequence) == sizeof(uint64_t) * 2);
static_assert(sizeof(AutoElementName) == sizeof(uint64_t));
#endif

} // namespace FlowUi

#if defined(FLOWUI_ELEMENT_ID_HAS_STD_SOURCE_LOCATION)
#undef FLOWUI_ELEMENT_ID_HAS_STD_SOURCE_LOCATION
#endif
