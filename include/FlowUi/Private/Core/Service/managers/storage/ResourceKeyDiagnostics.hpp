#pragma once
#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/ResourceKey.hpp"
namespace FlowUi::detail::managerStorage {
/** Validate spelling against retained development names, without declaring resources. */
[[nodiscard]] Status validateResourceKey(ResourceKey key) noexcept;
/** Adopt stable development text. Budget loss drops spelling; known collisions remain rejected. */
[[nodiscard]] ResourceKey retainResourceKey(ResourceKey key) noexcept;
/** Count retained spelling losses without affecting resource operation results. */
[[nodiscard]] uint64_t droppedResourceSpellings() noexcept;
/** Capture the exact requested name and qualifiers without changing its production outcome. */
void captureResourceRequestFailure(FlowUiError error, ResourceKey key,
								   std::string_view qualifiers = {}) noexcept;
/** Capture and propagate a handled production outcome using the same diagnostic occurrence. */
void reportResourceRequestFailure(const ErrorEventView& event, ResourceKey key,
								  std::string_view qualifiers = {}) noexcept;
} // namespace FlowUi::detail::managerStorage
