#pragma once
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"

#include "FlowUi/Private/Core/UserInterface/elementSystem/ElementRegistrationSupport.hpp"
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"

#include <cstdint>

#include "FlowUi/Private/Core/UserInterface/elementSystem/ElementInstanceKey.hpp"
#include "FlowUi/Public/Core/UserInterface/elementSystem/ElementSet.hpp"
#include "FlowUi/Public/Core/Service/identificationTypes/WindowId.hpp"
#if FLOWUI_CONFIG_DEV_MODE
#include "devSystems/devTooling/schema/DevSchemaRegistry.hpp"
#endif

namespace FlowUi {

namespace detail {
class AppRuntime;
}
class AppService;
class UiManager;
#if FLOWUI_CONFIG_DEV_MODE
namespace devSystems { class DevTimingRecorder; class MemorySampleSink; }
#endif

namespace detail::element {
template <typename Element>
class ElementInvocation;
}

namespace detail::storage {
class StorageBinding;
}

namespace detail::manager_storage {
class ElementStorageController;
struct ElementDefinitionRecord;
}

/**
 * @brief App-wide owner and public access point for Flow element runtime data.
 *
 * Obtain the initialized manager through AppService::elements(). State belongs to an
 * element instance in a particular window; resource payloads are shared by all
 * instances of one definition within the app. Use prepare() to create resources
 * ahead of the first invocation. Definitions without state/resources remain valid.
 *
 * Query state outside the element's own hook while its window and service
 * remain available. Lookups never create state. Check for failure first, then
 * for a successful null pointer when the instance has no state.
 *
 * State pointers expire at explicit erasure, transient collection following
 * a successful frame or window destruction. Reacquire them each frame. Invalid
 * owners, identities and access conditions are reported as errors.
 * Resources are constructed with AppService& when supported, otherwise by
 * default construction. A constructor or allocation exception propagates.
 * @ingroup flowui_element_system
 */
class ElementManager {
public:
	/**
	 * @brief Construct a detached manager; application code normally obtains the initialized App-owned manager.
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	ElementManager() = default;
	/**
	 * @brief Release owned service data. The application runtime controls this manager lifetime.
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	~ElementManager();

	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	ElementManager(const ElementManager&) = delete;
	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	ElementManager& operator=(const ElementManager&) = delete;
	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	ElementManager(ElementManager&&) = delete;
	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	ElementManager& operator=(ElementManager&&) = delete;

	/**
	 * @brief Borrow immutable state by local identity in one window.
	 *
	 * @return A borrowed pointer or nullptr for ordinary absence. See ElementManager
	 * for invalidation and error conditions.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.getStatePointerConst(counter, window, localId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto* state = *result;
	 * if (state) {
	 *     const int count = state->count;
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<const StateOf<Element>*> getStatePointerConst(
		const Element&,
		WindowId window,
		FlowElementID elementId) const noexcept try {
		return static_cast<const StateOf<Element>*>(readStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId)));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Borrow immutable state by global identity in one window.
	 *
	 * @return A borrowed pointer or nullptr for ordinary absence. See ElementManager
	 * for invalidation and error conditions.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.getStatePointerConst(counter, window, globalId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto* state = *result;
	 * if (state) {
	 *     const int count = state->count;
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<const StateOf<Element>*> getStatePointerConst(
		const Element&,
		WindowId window,
		GlobalFlowID elementId) const noexcept try {
		return static_cast<const StateOf<Element>*>(readStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId)));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Borrow immutable state by part identity in one window.
	 *
	 * @return A borrowed pointer or nullptr for ordinary absence. See ElementManager
	 * for invalidation and error conditions.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.getStatePointerConst(counter, window, partId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto* state = *result;
	 * if (state) {
	 *     const int count = state->count;
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<const StateOf<Element>*> getStatePointerConst(
		const Element&,
		WindowId window,
		FlowElementPartID elementId) const noexcept try {
		return static_cast<const StateOf<Element>*>(readStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId)));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Borrow mutable state by local identity in one window.
	 *
	 * @return A borrowed pointer or nullptr for ordinary absence. See ElementManager
	 * for invalidation and error conditions.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.getStatePointer(counter, window, localId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto* state = *result;
	 * if (state) {
	 *     const int count = state->count;
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<StateOf<Element>*> getStatePointer(
		const Element&,
		WindowId window,
		FlowElementID elementId) noexcept try {
		return static_cast<StateOf<Element>*>(modifyStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId)));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Borrow mutable state by global identity in one window.
	 *
	 * @return A borrowed pointer or nullptr for ordinary absence. See ElementManager
	 * for invalidation and error conditions.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.getStatePointer(counter, window, globalId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto* state = *result;
	 * if (state) {
	 *     const int count = state->count;
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<StateOf<Element>*> getStatePointer(
		const Element&,
		WindowId window,
		FlowElementPartID elementId) noexcept try {
		return static_cast<StateOf<Element>*>(modifyStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId)));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Borrow mutable state by part identity in one window.
	 *
	 * @return A borrowed pointer or nullptr for ordinary absence. See ElementManager
	 * for invalidation and error conditions.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.getStatePointer(counter, window, partId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const auto* state = *result;
	 * if (state) {
	 *     const int count = state->count;
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<StateOf<Element>*> getStatePointer(
		const Element&,
		WindowId window,
		GlobalFlowID elementId) noexcept try {
		return static_cast<StateOf<Element>*>(modifyStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId)));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Select the local instance for state erasure.
	 * @return True when existing state was selected. During a build the runtime
	 * applies erasure only on a successful frame and discards it on cancellation.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.eraseState(counter, window, localId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const bool erased = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<bool> eraseState(
		const Element&,
		WindowId window,
		FlowElementID elementId) noexcept try {
		return eraseStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Select the global instance for state erasure.
	 * @return True when existing state was selected. During a build the runtime
	 * applies erasure only on a successful frame and discards it on cancellation.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.eraseState(counter, window, globalId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const bool erased = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<bool> eraseState(
		const Element&,
		WindowId window,
		FlowElementPartID elementId) noexcept try {
		return eraseStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Select the part instance for state erasure.
	 * @return True when existing state was selected. During a build the runtime
	 * applies erasure only on a successful frame and discards it on cancellation.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.eraseState(counter, window, partId);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const bool erased = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
		requires HasState<Element>
	[[nodiscard]] Result<bool> eraseState(
		const Element&,
		WindowId window,
		GlobalFlowID elementId) noexcept try {
		return eraseStateErased(
			detail::element::elementDescriptor<Element>, window,
			detail::element::toInstanceKey(elementId));
	} catch (...) {
		const auto error = detail::currentExceptionError(ErrorSite::ElementResolveState);
		return unexpectedError(error);
	}

	/**
	 * @brief Collect all currently expired transient state for one window and return the number removed. Successful frame completion normally handles retirement.
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	[[nodiscard]] size_t collectStateGarbage(WindowId window) noexcept;

	/**
	 * @brief Prepare shared resources for one definition, if it declares any.
	 *
	 * @return ObjectNotInitialized if resources require an unavailable owner.
	 * Constructor and allocation exceptions propagate. Prepared definitions remain
	 * ready and preparation can be retried.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.prepare(counter);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement Element>
	[[nodiscard]] Status prepare(const Element&) {
		if constexpr (HasResources<Element>) {
			if (!service_ || !controller_ || !storage_)
				return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ElementResolveResource));
			(void)resolveResourcesErased(detail::element::elementDescriptor<Element>, true);
		}

		return {};
	}

	/**
	 * @brief Prepare an element set in order, skipping definitions without resources.
	 *
	 * @return ObjectNotInitialized if resources require an unavailable owner.
	 * Constructor and allocation exceptions propagate. Prepared definitions remain
	 * ready and preparation can be retried.
	 *
	 * @par Example
	 * The @ref md_docs_2api_2elements "Element API" defines \c Counter and its \c counter instance.
	 * @code{.cpp}
	 * auto result = elements.prepare(FlowUi::elementSet(counter, FlowUi::kButton));
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2elements "Element API"
	 */
	template <FlowElement... Elements>
	[[nodiscard]] Status prepare(const ElementSet<Elements...>&) {
		if constexpr ((HasResources<Elements> || ...)) {
			if (!service_ || !controller_ || !storage_)
				return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ElementResolveResource));
		}
		auto prepareElementType = [this]<typename Element>() {
			if constexpr (HasResources<Element>) {
				(void)resolveResourcesErased(
					detail::element::elementDescriptor<Element>, true);
			}
		};
		(prepareElementType.template operator()<Elements>(), ...);

		return {};
	}

#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Append observation-only development memory accounting to the borrowed sink. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
#endif
private:
	friend class detail::AppRuntime;
	// ElementInvocation is the narrow internal owner of registration, state lease,
	// and lazy resource access used by the compile-time builder pipeline.
	template <typename Element>
	friend class detail::element::ElementInvocation;

	void init(AppService& app, detail::storage::StorageBinding& storage);
	void destroy() noexcept;
	void registerWindow(WindowId window);
	void destroyWindow(WindowId window) noexcept;
	void beginWindowFrame(WindowId window, uint64_t epoch);
	void commitWindowFrame(WindowId window, uint64_t epoch) noexcept;
	void cancelWindowFrame(WindowId window, uint64_t epoch) noexcept;
	void attachTo(UiManager& uiManager) noexcept;
#if FLOWUI_CONFIG_DEV_MODE
	void setDevTimingRecorder(devSystems::DevTimingRecorder* recorder) noexcept {
		devTimingRecorder_ = recorder;
	}
	void setDevSchemaRegistry(devSystems::tooling::DevSchemaRegistry* registry) noexcept {
		devSchemaRegistry_ = registry;
	}
	template <FlowElement Element>
	void ensureDevSchemaElement() {
		if (devSchemaRegistry_) devSchemaRegistry_->ensureElement<Element>();
	}
#endif
	const detail::manager_storage::ElementDefinitionRecord& ensureRegistered(
		const detail::element::ElementRegistrationDescriptor& descriptor);
	[[nodiscard]] const void* readStateErased(
		const detail::element::ElementRegistrationDescriptor& descriptor,
		WindowId window,
		detail::element::ElementInstanceKey instanceKey) const;
	[[nodiscard]] void* modifyStateErased(
		const detail::element::ElementRegistrationDescriptor& descriptor,
		WindowId window,
		detail::element::ElementInstanceKey instanceKey);
	bool eraseStateErased(
		const detail::element::ElementRegistrationDescriptor& descriptor,
		WindowId window,
		detail::element::ElementInstanceKey instanceKey);
	[[nodiscard]] const void* resolveResourcesErased(
		const detail::element::ElementRegistrationDescriptor& descriptor,
		bool retryFailed);
	[[nodiscard]] detail::element::ResolvedElementStateInvocation beginStateInvocation(
		const detail::element::ElementRegistrationDescriptor& descriptor,
		WindowId window,
		detail::element::ElementInstanceKey instanceKey,
		ElementStatePolicy policy);
	void endStateInvocation(WindowId window) noexcept;

	// Borrowed by element resource construction for the application lifetime.
	AppService* service_ = nullptr;
	detail::storage::StorageBinding* storage_ = nullptr;
	detail::manager_storage::ElementStorageController* controller_ = nullptr;
	uint64_t controllerHandle_ = 0;
	uint32_t controllerName_ = 0;
#if FLOWUI_CONFIG_DEV_MODE
	devSystems::DevTimingRecorder* devTimingRecorder_ = nullptr;
	devSystems::tooling::DevSchemaRegistry* devSchemaRegistry_ = nullptr;
#endif
};

} // namespace FlowUi

#include "FlowUi/Private/Core/UserInterface/elementSystem/ElementInvocation.hpp"
