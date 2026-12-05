#pragma once

#include "FlowUi/Public/Contracts/renderer/NativeViewportResources.hpp"

namespace FlowUi::detail::renderer {
/** Bind the selected registered lifecycle authority without exporting untyped native access. */
struct NativeResourceAccessFactory {
	template <typename Storage>
	[[nodiscard]] static NativeResourceAccess create(Storage& storageSystem,
													 const storage::FrameToken& frame) noexcept {
		NativeResourceAccess access{};
		access.state_ = &storageSystem;
		access.domainIdentity_ = storageSystem.graphicsDomainIdentity();
		access.deviceEpoch_ = storageSystem.graphicsDeviceEpoch();
		access.window_ = frame.window;
		access.frame_ = frame;
		access.adopt_ = +[](void* state, const storage::NativeObjectGroupDesc& description,
							const storage::FrameToken& preparation) noexcept
			-> Result<storage::RendererObjectHandle> {
			try {
				auto& selected = *static_cast<Storage*>(state);
				selected.trackUses(preparation, {});
				return selected.adoptNativeGroupErased(description);
			} catch (...) {
				return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
			}
		};
		access.view_ = +[](void* state, storage::RendererObjectHandle handle, const void* type,
						   const storage::FrameToken& preparation) noexcept -> Result<const void*> {
			try {
				auto& selected = *static_cast<Storage*>(state);
				const std::array<storage::ResourceUse, 1> hold{storage::ResourceUse{
					storage::ResourceKind::RendererObject, handle.packed(),
					selected.storageDomainIdentity(), selected.graphicsDomainIdentity(),
					selected.graphicsDeviceEpoch()}};
				selected.trackUses(preparation, hold);
				const auto* group = selected.nativeGroupErased(handle, type);
				if (!group)
					return unexpectedError(
						makeError(ErrorCode::ResourceHandleInvalid, ErrorSite::ViewportPrepare));
				return group;
			} catch (...) {
				return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportPrepare));
			}
		};
		access.release_ =
			+[](void* state, storage::RendererObjectHandle handle) noexcept -> Status {
			try {
				static_cast<Storage*>(state)->releaseNativeGroupRegistration(handle);
				return {};
			} catch (...) {
				return unexpectedError(detail::currentExceptionError(ErrorSite::ViewportDestroy));
			}
		};
		return access;
	}
};
} // namespace FlowUi::detail::renderer
