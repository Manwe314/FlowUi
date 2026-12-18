#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ErrorReporting.hpp"
#include "FlowUi/Private/Contracts/renderer/RendererTeardownAuthority.hpp"

namespace FlowUi::test {

/** Dispose a fixture-owned registry only after CPU and actual fixture-native retirement. */
template <typename Storage, typename Retirement>
[[nodiscard]] Status disposeStorageAfterRetirement(Storage& storage, const void* owner,
												   Retirement&& retire) noexcept {
	const auto quiesced = storage.quiesceForTerminalRelease();
	if (!quiesced)
		return quiesced;
	auto disposition = retire();
	if (!disposition)
		return unexpectedError(disposition.error());
	namespace renderer = detail::renderer;
	renderer::TerminalReleaseState state;
	const renderer::TerminalReleaseBinding binding{
		.provider = owner,
		.graphicsDomainIdentity = storage.graphicsDomainIdentity(),
		.deviceEpoch = storage.graphicsDeviceEpoch(),
		.storageIdentity = storage.storageDomainIdentity(),
		.storageAttachmentGeneration = 1,
		.attemptIdentity = 1,
	};
	auto permit = renderer::TerminalReleaseAuthority::prepare(
		state, binding, *disposition, renderer::RetirementAssurance::NotApplicable);
	if (!permit)
		return unexpectedError(permit.error());
	if (const auto begun =
			renderer::TerminalReleaseAuthority::beginDisposal(state, std::move(*permit), binding);
		!begun)
		return begun;
	auto access = renderer::TerminalReleaseAuthority::access(state);
	if (!access)
		return unexpectedError(access.error());
	const auto disposed = storage.shutdown(*access);
	if (!disposed)
		detail::terminateForFatalError(disposed.error());
	renderer::TerminalReleaseAuthority::finish(state);
	return disposed;
}

/** An owned fixture encloses this guard and storage, and certifies its real native retirement. */
template <typename Storage>
class ScopedStorageCleanup final {
public:
	template <typename Fixture>
	ScopedStorageCleanup(Storage& storage, Fixture& fixture) noexcept
		: storage_(&storage), fixture_(&fixture),
		  dispose_([](Storage& selectedStorage, void* selectedFixture) noexcept {
			  return static_cast<Fixture*>(selectedFixture)->shutdownStorage(selectedStorage);
		  }) {}
	~ScopedStorageCleanup() noexcept {
		if (const auto disposed = dispose_(*storage_, fixture_); !disposed)
			detail::terminateForFatalError(disposed.error());
	}
	ScopedStorageCleanup(const ScopedStorageCleanup&) = delete;
	ScopedStorageCleanup& operator=(const ScopedStorageCleanup&) = delete;

private:
	Storage* storage_;
	void* fixture_;
	Status (*dispose_)(Storage&, void*) noexcept;
};

} // namespace FlowUi::test
