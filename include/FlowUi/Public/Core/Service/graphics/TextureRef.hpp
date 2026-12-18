#pragma once

#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/TextureHandle.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"
#include <cstdint>
#include <string_view>
#include <type_traits>

namespace FlowUi {

/** @brief Texture layout mode inside a target rectangle. */
enum class TextureFitMode : uint8_t {
	/** @brief Scale independently on each axis to fill the target rectangle. */
	Stretch = 0,
	/** @brief Fit the whole texture inside the target rectangle without cropping. */
	Contain = 1,
	/** @brief Fill the target rectangle while preserving aspect ratio; may crop. */
	Cover = 2,
	/** @brief Draw at source size without fit scaling. */
	None = 3,
};

/**
 * @brief Renderer texture reference returned by image, icon, and viewport managers.
 *
 * Treat this as a manager-owned handle with optional render settings. After
 * obtaining a TextureRef, application code may adjust fitMode and tintEnabled.
 * The handle, UV coordinates, and source dimensions are populated by
 * FlowUi managers and should normally be left unchanged. TextureRef owns no
 * GPU resource. Its numeric source selector remains portable; development spelling is retained.
 * Color textures must sample as linear RGB premultiplied by alpha. Their storage format may
 * apply sRGB encoding; image and icon managers normalize source pixels before upload.
 */
struct TextureRef {
	/**
	 * Numeric logical source selector, including canonical domain/window attribution.
	 */
	ResourceKey sourceKey{};

	/** @brief Create an unresolved texture selector without loading or validating it.
	 * The supplied domain replaces the key's domain. In a development build, runtime
	 * construction retains stable diagnostic text when available. Constant evaluation
	 * preserves the original view, so its backing spelling must remain valid.
	 * @param domain Manager namespace containing key.
	 * @param key Logical lookup selector.
	 * @param fit Texture sizing policy.
	 * @param tint Whether to multiply by the image command color.
	 * @return Reference with no resolved texture handle.
	 *
	 * @par Example
	 * @code{.cpp}
	 * const FlowUi::TextureRef texture = FlowUi::TextureRef::fromStable(
	 *     FlowUi::ResourceDomain::Icon, "icons/save",
	 *     FlowUi::TextureFitMode::Contain, true);
	 * @endcode
	 */
	[[nodiscard]] static constexpr TextureRef
	fromStable(ResourceDomain domain, ResourceKey key,
			   TextureFitMode fit = TextureFitMode::Contain, bool tint = false) noexcept {
		TextureRef result{};
		result.sourceDomain = domain;
		#if FLOWUI_CONFIG_DEV_MODE
		result.sourceKey = std::is_constant_evaluated()
							   ? key.withDomain(domain)
							   : detail::managerStorage::retainResourceKey(key.withDomain(domain));
#else
		result.sourceKey = key.withDomain(domain);
#endif
		result.fitMode = fit;
		result.tintEnabled = tint;
		return result;
	}

	/** @brief Manager-owned logical texture handle; do not edit manually. */
	TextureHandle handle{};
	/** Originating storage domain; manager-owned references cannot alias another application. */
	uint64_t storageDomainIdentity = 0;
	/** Stable manager lookup retained for overrides and baked changes. */
	ResourceDomain sourceDomain = ResourceDomain::Auto;

	/** @brief Manager-owned left U coordinate; do not edit manually. */
	float uv0x = 0.0f;
	/** @brief Manager-owned top V coordinate; do not edit manually. */
	float uv0y = 0.0f;
	/** @brief Manager-owned right U coordinate; do not edit manually. */
	float uv1x = 1.0f;
	/** @brief Manager-owned bottom V coordinate; do not edit manually. */
	float uv1y = 1.0f;

	/**
	 * @brief Texture fit behavior inside the target rectangle.
	 *
	 * Application code may change this after obtaining the TextureRef.
	 *
	 * @see FlowUi::TextureFitMode
	 */
	TextureFitMode fitMode = TextureFitMode::Contain;

	/** @brief Manager-owned source texture width in pixels; do not edit manually. */
	int32_t sourceWidth = 0;
	/** @brief Manager-owned source texture height in pixels; do not edit manually. */
	int32_t sourceHeight = 0;

	/**
	 * @brief Enable multiplication by the image command color while rendering.
	 *
	 * Application code may change this after obtaining the TextureRef.
	 */
	bool tintEnabled = false;

	/** Manager-owned signal that an unavailable optional visual emits no draw. */
	bool skipIfUnavailable = false;
};

} // namespace FlowUi
