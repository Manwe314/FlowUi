#pragma once

#include "FlowUi/Public/Core/Service/errorManagement/ErrorValue.hpp"
#if __has_include(<expected>)
#include <expected>
#endif

namespace FlowUi {

#if !defined(__cpp_lib_expected) || __cpp_lib_expected < 202202L
namespace detail {
struct UnexpectedFlowUiError {
	FlowUiError error{};
};
} // namespace detail
#endif

} // namespace FlowUi
