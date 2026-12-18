#pragma once

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorEvents.hpp"
#include <cstdio>
#include <exception>

namespace FlowUi {

namespace detail {

/* Route one occurrence through the active singleton App observer. */
#if FLOWUI_CONFIG_DEV_MODE
void reportErrorEvent(const ErrorEventView& event, const char* file = __builtin_FILE(),
					  const char* function = __builtin_FUNCTION(),
					  std::uint32_t line = __builtin_LINE(),
#if __has_builtin(__builtin_COLUMN)
					  std::uint32_t column = __builtin_COLUMN(),
					  std::uint64_t occurrence = 0u) noexcept;
#else
					  std::uint32_t column = 0u, std::uint64_t occurrence = 0u) noexcept;
#endif
#else
void reportErrorEvent(const ErrorEventView& event) noexcept;
#endif

/* Report fatal evidence through the common observer, then prohibit continuation. */
[[noreturn]] inline void terminateForFatalError(FlowUiError error) noexcept {
	static thread_local bool reportingFatal = false;
	if (reportingFatal) {
		std::fputs("FlowUi fatal reporting reentry\n", stderr);
		std::terminate();
	}
	reportingFatal = true;
	reportErrorEvent(ErrorEventView{
		.error = error,
		.kind = ErrorEventKind::Fatal,
		.resolution = ErrorResolution::Terminated,
		.inspection = FatalInspectionCapability::TerminalOnly,
	});
	std::terminate();
}

} // namespace detail

} // namespace FlowUi
