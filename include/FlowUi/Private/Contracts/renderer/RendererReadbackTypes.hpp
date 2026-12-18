#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"
#include "FlowUi/Public/Contracts/renderer/GraphicsTypes.hpp"
#include "FlowUi/Public/Core/Service/graphics/TextureRef.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/Result.hpp"
#include <optional>
#include <vector>

namespace FlowUi::detail::renderer {
/** A bounded renderer-owned observation; it never names a native pointer or frame slot. */
struct ReadbackTicket {
	uint64_t identity = 0;
	uint64_t domainIdentity = 0;
	uint64_t deviceEpoch = 0;
	[[nodiscard]] explicit operator bool() const noexcept { return identity != 0; }
	[[nodiscard]] bool operator==(const ReadbackTicket&) const noexcept = default;
};
/** Capture an already resolved color texture publication; no producer is invoked implicitly. */
struct ReadbackRequest {
	TextureRef source{};
	PixelExtent extent{}; /**< Zero in both axes selects the remaining view extent. */
	uint64_t maximumBytes = 64u * 1024u * 1024u;
	uint32_t x = 0, y = 0;
	uint32_t mipLevel = 0;	 /**< Relative to the published image view. */
	uint32_t arrayLayer = 0; /**< Relative to the published image view. */
};
enum class ReadbackState : uint8_t { Pending, Ready, Cancelled, Failed, Consumed };
enum class ReadbackOrientation : uint8_t { TopLeft };
/** Exact raw color texels with explicit storage format; padding bytes are excluded.
 * RGB decodes to linear premultiplied values; alpha is stored linearly. */
struct OwnedCpuImage {
	std::vector<std::byte> bytes;
	PixelExtent extent{};
	uint64_t rowStrideBytes = 0;
	TextureHandle sourceTexture{};
	uint64_t sourceStorageDomainIdentity = 0;
	uint32_t sourcePublicationRevision = 0;
	storage::PixelFormat format = storage::PixelFormat::Undefined;
	ReadbackOrientation orientation = ReadbackOrientation::TopLeft;
};
/** A successful ready poll moves the owned image once; later polls observe Consumed. */
struct ReadbackPoll {
	std::optional<OwnedCpuImage> image{};
	FlowUiError error{};
	uint64_t submissionSerial = 0;
	ReadbackState state = ReadbackState::Pending;
};
} // namespace FlowUi::detail::renderer
