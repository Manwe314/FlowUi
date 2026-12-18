#pragma once

#include "FlowUi/Private/Core/Service/errorManagement/ResultSupport.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/Service/errorManagement/ErrorValue.hpp"
#if __has_include(<expected>)
#include <expected>
#endif
#include <type_traits>
#include <utility>
#include <variant>

#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L
static_assert(FLOWUI_CONFIG_STD_EXPECTED == 1,
			  "FlowUi Result backend differs from the selected package.");
#else
static_assert(FLOWUI_CONFIG_STD_EXPECTED == 0,
			  "FlowUi Result backend differs from the selected package.");
#endif

namespace FlowUi {

#if defined(__cpp_lib_expected) && __cpp_lib_expected >= 202202L

/** @brief Own a successful value or a compact FlowUiError using std::expected.
 *
 * Test the result before selecting an alternative. Dereference and arrow require
 * success. error() requires failure. Calling value() on failure throws
 * std::bad_expected_access<FlowUiError>. The common interface is described
 * in @ref md_docs_2api_2values "Values and results". Additional std::expected APIs depend on the library.
 * @tparam T Successful result type; void represents success without a value.
 * @par Example
 * @code{.cpp}
 * const std::string title = "Inspector";
 * FlowUi::Result<std::string> copied{title};
 * FlowUi::Result<std::string> moved{std::string{"Inspector"}};
 * FlowUi::Result<std::string> failed = FlowUi::unexpectedError(FlowUi::makeError(
 *     FlowUi::ErrorCode::InvalidWindowConfiguration, FlowUi::ErrorSite::AppCreateWindow));
 * FlowUi::Result<std::string> emptyTitle{}; // Successful empty string.
 * @endcode
 */
template <typename T>
using Result = std::expected<T, FlowUiError>;

/** @brief Check whether an operation without a return payload succeeded.
 * @par Example
 * @code{.cpp}
 * FlowUi::Status success{};
 * if (success.has_value())
 *     success.value(); // No payload.
 *
 * FlowUi::Status failed = FlowUi::unexpectedError(FlowUi::makeError(
 *     FlowUi::ErrorCode::ObjectNotInitialized, FlowUi::ErrorSite::AppInitialize));
 * if (!failed) {
 *     FlowUi::FlowUiError& error = failed.error();
 *     const FlowUi::Status& readOnly = failed;
 *     const FlowUi::FlowUiError& observedError = readOnly.error();
 * }
 * @endcode
 */
using Status = Result<void>;

/** @brief Wrap a compact error for constructing a failed Result or Status.
 * @see Result for construction and Status for propagation.
 */
[[nodiscard]] constexpr std::unexpected<FlowUiError> unexpectedError(FlowUiError error) noexcept {
	return std::unexpected<FlowUiError>(error);
}

#else

/** @brief Own a successful value or FlowUiError when std::expected is unavailable.
 *
 * Require success before dereference or arrow and failure before error().
 * Here value(), dereference, arrow and non-void error() throw std::bad_variant_access
 * on inactive access. The fallback lacks monadic operations, emplace, swap and
 * std::expected-specific overloads. Constructing or moving a value may throw.
 * @tparam T Owned successful result type.
 * @par Example
 * @code{.cpp}
 * const std::string title = "Inspector";
 * FlowUi::Result<std::string> copied{title};
 * FlowUi::Result<std::string> moved{std::string{"Inspector"}};
 * FlowUi::Result<std::string> failed = FlowUi::unexpectedError(FlowUi::makeError(
 *     FlowUi::ErrorCode::InvalidWindowConfiguration, FlowUi::ErrorSite::AppCreateWindow));
 * FlowUi::Result<std::string> emptyTitle{}; // Successful empty string.
 * @endcode
 */
template <typename T>
class Result {
public:
	/** @brief Construct a successful result by default-constructing T.
	 * @see Result
	 */
	Result()
		requires std::is_default_constructible_v<T>
		: storage_(T{}) {}
	/** @brief Copy a successful value.
	 * @see Result
	 */
	Result(const T& value) : storage_(value) {}
	/** @brief Move a successful value.
	 * @see Result
	 */
	Result(T&& value) : storage_(std::move(value)) {}
	/** @brief Construct a failure from unexpectedError().
	 * @see Result
	 */
	Result(detail::UnexpectedFlowUiError failure) noexcept : storage_(failure.error) {}

	/** @brief Return whether the successful alternative is active.
	 * @par Example
	 * @code{.cpp}
	 * if (!result)
	 *     return FlowUi::unexpectedError(result.error()); // Preserve the original failure.
	 * @endcode
	 */
	[[nodiscard]] bool has_value() const noexcept { return storage_.index() == 0u; }
	/** @brief Equivalent to has_value(). */
	[[nodiscard]] explicit operator bool() const noexcept { return has_value(); }
	/** @brief Borrow the successful value.
	 * @throws std::bad_variant_access on failure.
	 * @par Example
	 * @code{.cpp}
	 * FlowUi::Result<std::string> title{std::string{"Inspector"}};
	 * if (title.has_value()) {
	 *     std::string& editable = title.value();
	 *     const auto& readOnly = std::as_const(title);
	 *     const std::string& observed = readOnly.value();
	 *     std::string owned = std::move(title).value();
	 * }
	 * @endcode
	 */
	[[nodiscard]] T& value() & { return std::get<0>(storage_); }
	/** @brief Borrow the successful value as const. Throws std::bad_variant_access on failure. */
	[[nodiscard]] const T& value() const& { return std::get<0>(storage_); }
	/** @brief Return an rvalue reference to the stored value. Move it out before the result expires.
	 * @throws std::bad_variant_access on failure. */
	[[nodiscard]] T&& value() && { return std::get<0>(std::move(storage_)); }
	/** @brief Borrow the successful value.
	 * @pre The result holds a value.
	 * @par Example
	 * @code{.cpp}
	 * FlowUi::Result<std::string> title{std::string{"Inspector"}};
	 * if (title) {
	 *     std::string& editable = *title;
	 *     const auto& readOnly = std::as_const(title);
	 *     const std::string& observed = *readOnly;
	 *     const std::size_t length = title->size();
	 *     const std::size_t observedLength = readOnly->size();
	 * }
	 * @endcode
	 */
	[[nodiscard]] T& operator*() & { return value(); }
	/** @brief Borrow the successful value as const.
	 * @pre The result holds a value. */
	[[nodiscard]] const T& operator*() const& { return value(); }
	/** @brief Return a pointer to the successful value.
	 * @pre The result holds a value. */
	[[nodiscard]] T* operator->() { return &value(); }
	/** @brief Return a const pointer to the successful value.
	 * @pre The result holds a value. */
	[[nodiscard]] const T* operator->() const { return &value(); }
	/** @brief Borrow the error.
	 * @throws std::bad_variant_access on success.
	 * @par Example
	 * @code{.cpp}
	 * FlowUi::Result<int> result = FlowUi::unexpectedError(FlowUi::makeError(
	 *     FlowUi::ErrorCode::InvalidWindowId, FlowUi::ErrorSite::AppAccessWindow, window));
	 * if (!result) {
	 *     FlowUi::FlowUiError& error = result.error();
	 *     const auto& readOnly = std::as_const(result);
	 *     const FlowUi::FlowUiError& observedError = readOnly.error();
	 * }
	 * @endcode
	 */
	[[nodiscard]] FlowUiError& error() & { return std::get<1>(storage_); }
	/** @brief Borrow the error as const. Throws std::bad_variant_access on success. */
	[[nodiscard]] const FlowUiError& error() const& { return std::get<1>(storage_); }

	/** @brief Copy the successful value, or convert fallback to T on failure.
	 * @par Example
	 * @code{.cpp}
	 * const std::string title = result.value_or(std::string{"Untitled"});
	 * @endcode
	 */
	template <typename U>
	[[nodiscard]] T value_or(U&& fallback) const& {
		return has_value() ? std::get<0>(storage_) : static_cast<T>(std::forward<U>(fallback));
	}

private:
	std::variant<T, FlowUiError> storage_;
};

/** @brief Represent success without a payload in the compatibility backend.
 * Default construction succeeds. value() throws std::bad_variant_access on
 * failure. Read error() only on failure, even though its storage always exists.
 * @see Status
 */
template <>
class Result<void> {
public:
	/** @brief Construct a successful no-value result.
	 * @see Status
	 */
	Result() noexcept = default;
	/** @brief Construct a failed no-value result from unexpectedError().
	 * @see Status
	 */
	Result(detail::UnexpectedFlowUiError failure) noexcept : error_(failure.error), hasValue_(false) {}
	/** @brief Return whether the no-value operation succeeded. */
	[[nodiscard]] bool has_value() const noexcept { return hasValue_; }
	/** @brief Equivalent to has_value(). */
	[[nodiscard]] explicit operator bool() const noexcept { return has_value(); }
	/** @brief Validate success. Throws std::bad_variant_access on failure. */
	void value() const {
		if (!hasValue_)
			throw std::bad_variant_access{};
	}
	/** @brief Borrow the stored error. Meaningful only on failure. */
	[[nodiscard]] FlowUiError& error() & noexcept { return error_; }
	/** @brief Borrow the stored error as const. Meaningful only on failure. */
	[[nodiscard]] const FlowUiError& error() const& noexcept { return error_; }

private:
	FlowUiError error_{};
	bool hasValue_ = true;
};

/** @brief Check whether an operation without a return payload succeeded.
 * @par Example
 * @code{.cpp}
 * FlowUi::Status success{};
 * if (success.has_value())
 *     success.value(); // No payload.
 *
 * FlowUi::Status failed = FlowUi::unexpectedError(FlowUi::makeError(
 *     FlowUi::ErrorCode::ObjectNotInitialized, FlowUi::ErrorSite::AppInitialize));
 * if (!failed) {
 *     FlowUi::FlowUiError& error = failed.error();
 *     const FlowUi::Status& readOnly = failed;
 *     const FlowUi::FlowUiError& observedError = readOnly.error();
 * }
 * @endcode
 */
using Status = Result<void>;

/** @brief Wrap a compact error for constructing a failed compatibility Result or Status.
 * @see Result for construction and Status for propagation.
 */
[[nodiscard]] constexpr detail::UnexpectedFlowUiError unexpectedError(FlowUiError error) noexcept {
	return detail::UnexpectedFlowUiError{error};
}

#endif

} // namespace FlowUi
