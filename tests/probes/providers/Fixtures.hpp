#pragma once

#include "FlowUi/Public/Core/Service/managers/IconManager.hpp"
#include <cstddef>
#include <vector>

namespace FlowUi::test {
/** Return synthetic font data in a format understood only by this provider. */
[[nodiscard]] std::vector<std::byte> makeFont();
/** Inject a malformed font into an actual registration request. */
void rejectFont(bool reject) noexcept;
/** Reject an invalid raster before publication, then retry with a valid document. */
[[nodiscard]] Status checkIconRollback(IconManager& icons) noexcept;
/** Check the provider calls and resource lifetime after the app has retired. */
void verifyRetirement();
} // namespace FlowUi::test
