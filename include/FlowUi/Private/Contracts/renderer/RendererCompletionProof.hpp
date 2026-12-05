#pragma once

#include "FlowUi/Private/Contracts/storage/StorageTypes.hpp"

namespace FlowUi::detail::renderer {

/** Trusted provider boundary: issue proof only after observing the exact native fence/timeline.
 * This private authority is for selected execution providers and controlled recording fixtures.
 * An accepted submission receipt alone never establishes its completion.
 */
class CompletionProofAuthority final {
public:
	/** Bind observed native completion to its previously admitted registry/domain/lane identity. */
	[[nodiscard]] static storage::CompletionProof
	observe(storage::SubmissionToken submission) noexcept {
		return storage::CompletionProof{submission};
	}
};

} // namespace FlowUi::detail::renderer
