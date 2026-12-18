#pragma once
#include "FlowUi/Private/Core/Service/errorManagement/ApiBoundary.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/StorageRecordAccess.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyNormalization.hpp"
#include "FlowUi/Private/Core/Service/managers/storage/ResourceKeyDiagnostics.hpp"

#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#include "FlowUi/Public/Core/BootStrap/RendererBuildInfo.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <new>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>

#include "FlowUi/Public/Core/Service/errorManagement/Error.hpp"
#include "FlowUi/Private/Core/Service/managers/actions/ActionBinding.hpp"
#include "FlowUi/Private/Core/Runtime/memory/PersistentRecord.hpp"
#include "FlowUi/Private/Core/Service/managers/actions/UiActionBinding.hpp"
#include "FlowUi/Public/Core/Service/managers/types/ActionTypes.hpp"

namespace FlowUi {

/** @addtogroup flowui_action_manager
 * @{
 */

namespace detail {
class AppRuntime;
}
class UiManager;
class ActionManager;

namespace detail::storage {
class StorageBinding;
}
namespace devSystems { class MemorySampleSink; }

namespace detail::manager_storage {
struct ActionManagerState;
}

namespace detail::action {
struct ActionManagerAccess;
}

/**
 * @brief Retained application actions addressed by ResourceKey selectors.
 *
 * Obtain this facade from ActionManager::appActions(). Calls resolve the current
 * binding at invocation time, so existing AppActionCall values follow rebinds.
 * Bind once, typically in setup through the checked AppService::actions() borrow.
 * In a builder use ui.actions().appActions() and guard against repeated registration.
 *
 * Binding accepts a function or member pointer, a stateless concrete callable,
 * or an explicitly borrowed callable. Keep every pointer target and object passed
 * by std::ref or std::cref alive until the binding retires and active calls finish.
 * A callback host can retain bindings after run() returns. The examples use
 * process-lifetime counters to keep those borrows valid.
 *
 * Binding validation and publication failures are returned. Exceptions from
 * constructing a callable propagate to the caller.
 */
class AppActions {
public:
	/** @brief Select a logical name; a valid unbound name remains a valid call. */
	[[nodiscard]] Result<AppActionCall> select(ResourceKey key) const noexcept;
	/** @brief Probe binding membership after validating the selector. */
	[[nodiscard]] Result<bool> isBound(ResourceKey key) const noexcept;
	/** @brief Replace an existing binding by name under the same lifetime rules as bind().
	 * A missing binding is an error. Active invocations finish on the original binding. */
	template <typename Callable, typename... Resources>
	[[nodiscard]] Result<AppActionCall> rebind(ResourceKey key, Callable&& callable,
											   Resources&&... resources);

	/**
	 * @brief Bind a previously unused app-wide action key.
	 * @return A call that resolves the current binding for this identity.
	 *
	 * @par Example
	 * @code{.cpp}
	 * static unsigned saveCount = 0;
	 * auto& appActions = ui.actions().appActions();
	 * auto result = appActions.bind(FlowUi::ResourceKey{"docs.save"},
	 *     [](unsigned& count) { ++count; }, std::ref(saveCount));
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const FlowUi::AppActionCall save = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	template <typename Callable, typename... Resources>
	[[nodiscard]] Result<AppActionCall> bind(ResourceKey key, Callable&& callable,
											 Resources&&... resources);

	/**
	 * @brief Bind an unused app-wide key and copy the descriptor's diagnostic name.
	 * @return A call that follows later rebindings of this key.
	 *
	 * @par Example
	 * @code{.cpp}
	 * static unsigned saveCount = 0;
	 * auto& appActions = ui.actions().appActions();
	 * auto result = appActions.bind(
	 *     FlowUi::AppActionDescriptor{.key = "docs.save", .debugName = "Save"},
	 *     [](unsigned& count) { ++count; }, std::ref(saveCount));
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const FlowUi::AppActionCall save = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	template <typename Callable, typename... Resources>
	[[nodiscard]] Result<AppActionCall> bind(AppActionDescriptor descriptor, Callable&& callable,
											 Resources&&... resources);

	/**
	 * @brief Return whether the key or call currently resolves to a live binding; an empty or unavailable binding is false.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] bool isBound(AppActionCall call) const noexcept;
	/**
	 * @brief Retire a binding and return whether one was removed. Successful false is ordinary absence; already active invocations may finish.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto& appActions = ui.actions().appActions();
	 * auto result = appActions.unbind(key);
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const bool removed = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] Result<bool> unbind(ResourceKey key) noexcept;

	/**
	 * @brief Replace an existing binding and preserve its identity.
	 * The example assumes docs.save is already bound. Active calls finish
	 * on their original binding. An absent binding is an error. Keep replacement
	 * resources alive under the same rules as bind().
	 *
	 * @par Example
	 * @code{.cpp}
	 * static unsigned saveCount = 0;
	 * auto& appActions = ui.actions().appActions();
	 * auto result = appActions.rebind(
	 *     FlowUi::AppActionDescriptor{.key = "docs.save", .debugName = "Save"},
	 *     [](unsigned& count) { ++count; }, std::ref(saveCount));
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const FlowUi::AppActionCall save = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	template <typename Callable, typename... Resources>
	[[nodiscard]] Result<AppActionCall> rebind(AppActionDescriptor descriptor, Callable&& callable,
											   Resources&&... resources);

	/**
	 * @brief Invoke synchronously and discard any returned payload.
	 *
	 * Callback exceptions propagate. Prior side effects remain in place.
	 * @return Invoked if the callable ran, otherwise Empty, Unbound or Disabled.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto& appActions = ui.actions().appActions();
	 * const FlowUi::ActionInvocationStatus outcome = appActions.invoke(call);
	 * const bool invoked = outcome == FlowUi::ActionInvocationStatus::Invoked;
	 * @endcode
	 */
	[[nodiscard]] ActionInvocationStatus invoke(AppActionCall call);

	/**
	 * @brief Invoke only if the bound result type matches Result exactly.
	 * @tparam Result Use void or an owned type with nonthrowing destruction.
	 * References and arrays are rejected at compile time.
	 * @return ActionResult with the payload or an ActionInvokeError indicating
	 * Empty, Unbound, Disabled or ResultTypeMismatch.
	 * Exceptions from the callback or moving the result propagate.
	 * Side effects persist and the operation is never retried automatically.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto& appActions = ui.actions().appActions();
	 * auto result = appActions.invokeFor<int>(countCall);
	 * if (!result) {
	 *     const FlowUi::ActionInvokeError error = result.error();
	 *     return; // Handle the dispatch failure in the surrounding application code.
	 * }
	 * const int displayedCount = result.value();
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	template <typename Result>
	[[nodiscard]] ActionResult<Result> invokeFor(AppActionCall call);

	/**
	 * @brief Observe effective enabled state directly; empty, unavailable and unbound calls are disabled.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] AppActionAvailability availability(AppActionCall call) const noexcept;
	/**
	 * @brief Update the enabled flag of a live binding. Successful false means that no live binding matched the identity.
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto& appActions = ui.actions().appActions();
	 * auto result = appActions.setAvailability(key, {.enabled = false});
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const bool updated = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] Result<bool> setAvailability(ResourceKey key, AppActionAvailability availability) noexcept;

private:
	friend class ActionManager;
	explicit AppActions(ActionManager& owner) noexcept : owner_(&owner) {}
	ActionManager* owner_ = nullptr;
};

/**
 * @brief Construct compact UI calls from typed recipes and borrowed resources.
 *
 * Obtain this facade from ActionManager::uiActions(). It does not create a
 * retained app-action binding; copied calls continue to borrow their arguments.
 */
class UiActions {
public:
	/**
	 * @brief Validate a UiAction recipe selector, then pack its arguments into a checked direct
	 * UiActionCall with no retained app binding.
	 *
	 * Match the recipe's argument types. Value arguments are stored inline and must
	 * fit UiActionCall::InlineBytes (two pointer widths, at least 16 bytes). Referenced
	 * lvalues must outlive every call copy. Perform any fallible conversion before make().
	 * The compiler checks size and requires nonthrowing argument conversions.
	 *
	 * @par Example
	 * @code{.cpp}
	 * bool panelOpen = false;
	 * constexpr auto toggle = FlowUi::UiAction("docs.toggle", [](bool& open) { open = !open; });
	 * auto& uiActions = ui.actions().uiActions();
	 * auto result = uiActions.make(toggle, panelOpen);
	 * if (!result) throw FlowUi::FlowUiException(result.error());
	 * const FlowUi::UiActionCall call = *result;
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	template <typename Operation, typename... Resources>
	[[nodiscard]] Result<UiActionCall> make(
		UiActionRecipe<Operation> recipe,
		Resources&&... resources) const noexcept;

private:
	friend class ActionManager;
	explicit UiActions(ActionManager& owner) noexcept : owner_(&owner) {}
	ActionManager* owner_ = nullptr;
};

/**
 * @brief Dispatch retained application actions and inline UI calls.
 *
 * Check AppService::actions() and borrow result->get(), or use ui.actions()
 * directly in a builder. Use appActions() for retained bindings and uiActions()
 * for inline recipes.
 * Calls run synchronously on the caller's thread. The manager owns retained
 * binding records, while callables and resource references follow the borrowing
 * contracts of AppActions::bind() and UiActions::make().
 */
class ActionManager {
public:
	/**
	 * @brief Construct a detached manager; application code normally obtains the initialized App-owned manager.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
    template <bool headerConfigurationMatches = FLOWUI_CONFIG_HEADER_COMPATIBLE>
	ActionManager() noexcept
		: appActions_(*this), uiActions_(*this) {
		static_assert(
			headerConfigurationMatches,
			"ActionManager construction requires headers matching the configured FlowUi library.");
		// Detached construction also crosses the package/profile boundary.
		static_cast<void>(detail::FLOWUI_CONFIG_ABI_SYMBOL());
	}
	/**
	 * @brief Release owned service data. The application runtime controls this manager lifetime.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	~ActionManager();

	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	ActionManager(const ActionManager&) = delete;
	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	ActionManager& operator=(const ActionManager&) = delete;
	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	ActionManager(ActionManager&&) = delete;
	/**
	 * @brief Copying and moving are disabled as declared; use the App-owned instance by reference.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	ActionManager& operator=(ActionManager&&) = delete;

	/**
	 * @brief Borrow the mutable or const facade for retained application actions. The manager owns this facade.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] AppActions& appActions() noexcept { return appActions_; }
	/**
	 * @brief Borrow the mutable or const facade for retained application actions. The manager owns this facade.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] const AppActions& appActions() const noexcept { return appActions_; }
	/**
	 * @brief Borrow the mutable or const facade for inline UI action creation. The manager owns this facade.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] UiActions& uiActions() noexcept { return uiActions_; }
	/**
	 * @brief Borrow the mutable or const facade for inline UI action creation. The manager owns this facade.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] const UiActions& uiActions() const noexcept { return uiActions_; }

	/**
	 * @brief Invoke a general action synchronously and discard any returned payload.
	 * Direct invocation uses the supplied source, empty by default. Within UI builds
	 * use ui.invoke(call) for window attribution or context.invoke(call) in an element
	 * interaction hook to preserve the element and hook as well.
	 *
	 * Callback exceptions propagate. Prior side effects remain in place.
	 * @return Invoked if the callable ran, otherwise Empty, Unbound or Disabled.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 *
	 * @par Example
	 * @code{.cpp}
	 * auto& manager = ui.actions();
	 * const FlowUi::ActionInvocationStatus outcome = manager.invoke(call);
	 * const bool invoked = outcome == FlowUi::ActionInvocationStatus::Invoked;
	 * @endcode
	 */
	[[nodiscard]] ActionInvocationStatus invoke(ActionCall call,
												ActionInvocationSource source = {});

	/**
	 * @brief Observe effective enabled state directly; empty, unavailable and unbound calls are disabled.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] ActionAvailability availability(ActionCall call) const noexcept;
#if FLOWUI_CONFIG_DEV_MODE
	/** @brief Callable-free action metadata borrowed during a developer visitor. */
	struct DevActionView {
		/** @brief Identity, availability, counters, and diagnostic source snapshot. */
		ActionDebugInfo debug{};
		/** @brief Process-local callable type fingerprint; zero when unavailable. */
		std::uint64_t callableTypeHash = 0;
		/** @brief Process-local result type fingerprint; zero denotes void. */
		std::uint64_t resultTypeHash = 0;
		/** @brief Whether tooling may reconstruct this call without borrowed resources. */
		bool reconstructable = false;
	};
	/** @brief Synchronous observation callback; return false to stop visitation. Arguments are borrowed for the call. */
	using DevActionVisitor = bool (*)(void*, const DevActionView&);
	/** @brief Read the action catalogue revision. Available only with FLOWUI_CONFIG_DEV_MODE. */
	[[nodiscard]] std::uint64_t devRevision() const noexcept;
	/** @brief Return the number of currently published entries in this development catalogue. */
	[[nodiscard]] std::size_t devActionCount() const noexcept;
	/**
	 * @brief Visit borrowed action metadata synchronously in FLOWUI_CONFIG_DEV_MODE.
	 *
	 * Copy any metadata needed after the callback returns. Exceptions from storage or
	 * the visitor are converted to errors.
	 * @return True on completion, false on early stop or when storage or the visitor
	 * is unavailable.
	 *
	 * @par Example
	 * @code{.cpp}
	 * #if FLOWUI_CONFIG_DEV_MODE
	 * std::size_t boundCount = 0;
	 * auto result = ui.actions().visitDevActions(&boundCount,
	 *     [](void* userData, const FlowUi::ActionManager::DevActionView& view) {
	 *         auto& count = *static_cast<std::size_t*>(userData);
	 *         if (view.debug.bound) ++count;
	 *         return true;
	 *     });
	 * if (!result) {
	 *     throw FlowUi::FlowUiException(result.error());
	 * }
	 * const bool completed = *result;
	 * #endif
	 * @endcode
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] Result<bool> visitDevActions(void* userData, DevActionVisitor visitor) const noexcept;
	/** @brief Reconstruct a developer catalogue call without invoking it.
	 * For an app action, nonzero expected hashes must match the live binding.
	 * UI recipes require a reconstructable prototype with no bound resources.
	 * @return An empty call for kind None and ID zero, or std::nullopt when the
	 * requested entry is missing, incompatible or cannot be reconstructed. */
	[[nodiscard]] std::optional<ActionCall> makeDevActionCall(
		ActionCallKind kind,
		std::uint64_t stableId,
		std::uint64_t expectedCallableTypeHash = 0,
		std::uint64_t expectedResultTypeHash = 0) const noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE && FLOWUI_CONFIG_DEV_MEMORY_LEVEL >= 2
	/** @brief Append observation-only memory accounting to sink without transferring storage ownership. */
	void appendDevMemorySamples(devSystems::MemorySampleSink& sink) const noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE
	/**
	 * @brief Available only with FLOWUI_CONFIG_DEV_MODE. Return a direct diagnostic snapshot of the call without invoking it.
	 *
	 * @see @ref md_docs_2api_2action__manager "Action Manager"
	 */
	[[nodiscard]] std::optional<ActionDebugInfo> debugInfo(ActionCall call) const noexcept;
#endif

private:
	friend class detail::AppRuntime;
	friend class UiManager;
	friend class AppActions;
	friend class UiActions;
	friend struct detail::action::ActionManagerAccess;

	class InvocationLease {
	public:
		InvocationLease() = default;
		InvocationLease(
			ActionManager& owner,
			detail::storage::PersistentRecordHandle handle,
			detail::action::AppActionBindingHeader& header,
			void* payload) noexcept
			: owner_(&owner), handle_(handle), header_(&header), payload_(payload) {}
		InvocationLease(const InvocationLease&) = delete;
		InvocationLease& operator=(const InvocationLease&) = delete;
		InvocationLease(InvocationLease&& other) noexcept;
		InvocationLease& operator=(InvocationLease&& other) noexcept;
		~InvocationLease();

		[[nodiscard]] explicit operator bool() const noexcept { return header_ != nullptr; }
		[[nodiscard]] detail::action::AppActionBindingHeader& header() const noexcept { return *header_; }
		[[nodiscard]] void* payload() const noexcept { return payload_; }
		void noteSuccess(bool discardedResult) noexcept;
		void noteException() noexcept;

	private:
		void release() noexcept;
		ActionManager* owner_ = nullptr;
		detail::storage::PersistentRecordHandle handle_{};
		detail::action::AppActionBindingHeader* header_ = nullptr;
		void* payload_ = nullptr;
	};

	void init(detail::storage::StorageBinding& storage);
	void destroy() noexcept;
	void attachTo(UiManager& ui) noexcept;

	[[nodiscard]] detail::manager_storage::ActionManagerState& state();
	[[nodiscard]] const detail::manager_storage::ActionManagerState& state() const;
	[[nodiscard]] Status validateBindingRequest(std::uint64_t id, bool replacement) const;
	void publishBinding(
		std::uint64_t id,
		detail::storage::PersistentRecordHandle handle,
		bool replacement);
	void retireBinding(detail::storage::PersistentRecordHandle handle) noexcept;
	void releaseInvocation(
		detail::storage::PersistentRecordHandle handle,
		detail::action::AppActionBindingHeader& header) noexcept;
	[[nodiscard]] InvocationLease beginInvocation(
		AppActionCall call,
		uint64_t requestedResultType,
		bool resultRequired,
		ActionInvocationSource source,
		ActionInvokeError& error);
	ActionInvocationStatus invokeApp(
		AppActionCall call,
		ActionInvocationSource source);
#if FLOWUI_CONFIG_DEV_MODE
	void resetInvocationDiagnostics(std::uint64_t id) noexcept;
	void reportInvocationError(AppActionCall call, ActionInvokeError error) noexcept;
#endif
#if FLOWUI_CONFIG_DEV_MODE || FLOWUI_CONFIG_BAKED_CHANGES
	void noteUiRecipe(
		std::uint64_t recipeId,
		const UiActionCall* reconstructable
#if FLOWUI_CONFIG_DEV_MODE
		, std::string_view debugName,
		ActionSourceLocation source
#endif
		) noexcept;
#endif
	template <typename Callable, typename... Resources>
	[[nodiscard]] Result<AppActionCall> bindTyped(
		AppActionDescriptor descriptor,
		bool replacement,
		Callable&& callable,
		Resources&&... resources);

	detail::storage::StorageBinding* storage_ = nullptr;
	uint64_t stateHandle_ = 0;
	uint64_t stateName_ = 0;
	AppActions appActions_;
	UiActions uiActions_;
#if FLOWUI_CONFIG_DEV_MODE || FLOWUI_CONFIG_BAKED_CHANGES
	struct DevUiRecipeRecord {
		std::uint64_t id = 0;
		UiActionCall prototype{};
		bool reconstructable = false;
#if FLOWUI_CONFIG_DEV_MODE
		std::string_view debugName{};
		ActionSourceLocation source{};
#endif
	};
	std::vector<DevUiRecipeRecord> devUiRecipes_{};
#if FLOWUI_CONFIG_DEV_MODE
	std::uint64_t devRevision_ = 1;
#endif
#endif
};

template <typename Operation, typename... Resources>
Result<UiActionCall> UiActions::make(
	UiActionRecipe<Operation> recipe,
	Resources&&... resources) const noexcept {
	if (!recipe.anonymous) {
		const auto canonical = detail::managerStorage::normalizeResourceKey(
			recipe.key, ResourceDomain::UiAction, detail::managerStorage::ResourceScope::AppShared);
		if (!canonical)
			return unexpectedError(canonical.error());
		recipe.key = detail::managerStorage::retainResourceKey(recipe.key);
		recipe.recipeId = recipe.key.value;
#if FLOWUI_CONFIG_DEV_MODE
		recipe.debugName = recipe.key.debugName;
#endif
	}
	using Traits = detail::ui_action::CallableSignature<decltype(&Operation::operator())>;
	using Parameters = typename Traits::Arguments;
	using Arguments = std::tuple<Resources&&...>;
	constexpr std::size_t parameterCount = std::tuple_size_v<Parameters>;
	static_assert(parameterCount == sizeof...(Resources),
		"FlowUi UiAction resource count does not match the recipe parameter count.");

	if constexpr (parameterCount == sizeof...(Resources)) {
		constexpr auto indexes = std::make_index_sequence<parameterCount>{};
		static_assert(
			detail::ui_action::argumentsCanBind<Parameters, Arguments>(indexes),
			"FlowUi UiAction resources do not satisfy the recipe parameter types; references require matching lvalues.");
		static_assert([]<std::size_t... Index>(std::index_sequence<Index...>) {
			return ((std::is_lvalue_reference_v<std::tuple_element_t<Index, Parameters>> ||
				std::is_nothrow_constructible_v<
					detail::ui_action::StoredArgumentT<std::tuple_element_t<Index, Parameters>>,
					std::tuple_element_t<Index, Arguments>>) && ...);
		}(indexes), "FlowUi UiAction argument conversions must not throw; convert fallible values before packing the action.");
		static_assert(
			detail::ui_action::StoredBytes<Parameters> <= UiActionCall::InlineBytes,
			"FlowUi UiAction arguments exceed inline storage; borrow a context object or use an element-specific callback.");

		UiActionCall call{};
		auto arguments = std::forward_as_tuple(std::forward<Resources>(resources)...);
		detail::ui_action::packArguments<Parameters>(
			call.payload_.data(), std::move(arguments), indexes);
		call.invokeThunk_ = &detail::ui_action::invokeRecipe<Operation>;
#if FLOWUI_CONFIG_DEV_MODE
		call.recipeId_ = recipe.recipeId;
		call.reconstructable_ = parameterCount == 0u && !recipe.anonymous;
		call.recipeName_ = recipe.debugName;
		call.definitionSource_ = recipe.definitionSource;
#endif
#if FLOWUI_CONFIG_DEV_MODE || FLOWUI_CONFIG_BAKED_CHANGES
		if (!recipe.anonymous)
			owner_->noteUiRecipe(
			recipe.recipeId, parameterCount == 0u ? &call : nullptr
#if FLOWUI_CONFIG_DEV_MODE
			, recipe.debugName, recipe.definitionSource
#endif
		);
#endif
		return call;
	} else {
		return unexpectedError(
			makeError(ErrorCode::InvalidResourceKey, ErrorSite::ResourceNormalizeKey));
	}
}

template <typename Callable, typename... Resources>
Result<AppActionCall> AppActions::bind(ResourceKey key, Callable&& callable,
									   Resources&&... resources) {
	std::string_view debugName{};
#if FLOWUI_CONFIG_DEV_MODE
	debugName = key.debugName;
#endif
	return bind(AppActionDescriptor{.key = key, .debugName = debugName},
				std::forward<Callable>(callable), std::forward<Resources>(resources)...);
}

template <typename Callable, typename... Resources>
Result<AppActionCall> AppActions::rebind(ResourceKey key, Callable&& callable,
									 Resources&&... resources) {
	std::string_view debugName{};
#if FLOWUI_CONFIG_DEV_MODE
	debugName = key.debugName;
#endif
	return rebind(AppActionDescriptor{.key = key, .debugName = debugName},
				  std::forward<Callable>(callable), std::forward<Resources>(resources)...);
}

template <typename Callable, typename... Resources>
Result<AppActionCall> AppActions::bind(
	AppActionDescriptor descriptor,
	Callable&& callable,
	Resources&&... resources) {
	return owner_->bindTyped(
		descriptor,
		false,
		std::forward<Callable>(callable),
		std::forward<Resources>(resources)...);
}

template <typename Callable, typename... Resources>
Result<AppActionCall> AppActions::rebind(
	AppActionDescriptor descriptor,
	Callable&& callable,
	Resources&&... resources) {
	return owner_->bindTyped(
		descriptor,
		true,
		std::forward<Callable>(callable),
		std::forward<Resources>(resources)...);
}

template <typename Callable, typename... Resources>
Result<AppActionCall> ActionManager::bindTyped(
	AppActionDescriptor descriptor,
	bool replacement,
	Callable&& callable,
	Resources&&... resources) {
	using StoredCallable = std::decay_t<Callable>;
	static_assert(detail::action::StorableCallable<StoredCallable>,
		"FlowUi app actions require a function/member pointer, stateless callable, or explicitly borrowed callable.");
	static_assert((detail::action::BorrowedResource<std::decay_t<Resources>> && ...),
		"FlowUi app action resources are borrowed; pass pointers or std::ref/std::cref.");
	using Payload = detail::action::AppActionBindingPayload<
		StoredCallable,
		std::decay_t<Resources>...>;
	using PayloadResult = detail::action::PayloadResult<Payload>;
	static_assert(!std::is_reference_v<PayloadResult> && !std::is_array_v<PayloadResult>,
		"FlowUi app action results cannot be references or arrays; return a pointer or reference_wrapper.");
	static_assert(std::is_void_v<PayloadResult> || std::is_move_constructible_v<PayloadResult>,
		"FlowUi app action results must be move constructible.");
	static_assert(std::is_void_v<PayloadResult> || std::is_nothrow_destructible_v<PayloadResult>,
		"FlowUi owned app action results must have non-throwing destructors.");

	if (!storage_) return unexpectedError(makeError(ErrorCode::ObjectNotInitialized, ErrorSite::ActionBind));
	const auto canonical = detail::managerStorage::normalizeResourceKey(
		descriptor.key, ResourceDomain::AppAction, detail::managerStorage::ResourceScope::AppShared);
	if (!canonical)
		return unexpectedError(canonical.error());
	auto validation = validateBindingRequest(canonical->name, replacement);
	if (!validation) return unexpectedError(validation.error());
	detail::storage::StorageRecordAccess recordStorage{*storage_};
	detail::storage::StringId debugName = 0;
#if FLOWUI_CONFIG_DEV_MODE
	const std::string_view effectiveName = descriptor.debugName.empty()
		? std::string_view{"flowui.app_action.binding"}
		: descriptor.debugName;
	debugName = recordStorage.intern(effectiveName);
	descriptor.key = detail::managerStorage::retainResourceKey(descriptor.key);
#endif
	detail::storage::PersistentRecordHandle handle{};
	try {
		handle =
			detail::storage::createTypedPersistentRecord<detail::action::AppActionBindingHeader,
														 Payload>(
				recordStorage,
				detail::storage::PersistentRecordCreateInfo{
					.kind = detail::storage::ResourceKind::AppActionBinding,
					.window = InvalidWindowId,
					.debugName = debugName,
				},
				[descriptor, debugName](detail::action::AppActionBindingHeader& header,
										const detail::storage::AlignedRecordLayout&) {
					header.id = descriptor.key.value;
#if FLOWUI_CONFIG_DEV_MODE
						header.keyName = descriptor.key.debugName;
#endif
					header.callableTypeHash = detail::typeHash<StoredCallable>();
					header.resultTypeHash = detail::action::resultTypeHash<Payload>();
					header.debugName = debugName;
					header.invokeDiscard = &detail::action::invokeDiscard<Payload>;
					if constexpr (!std::is_void_v<PayloadResult>) {
						header.invokeResult = &detail::action::invokeResult<Payload>;
					}
				},
				StoredCallable(std::forward<Callable>(callable)),
				std::decay_t<Resources>(std::forward<Resources>(resources))...);
	} catch (const std::bad_alloc&) {
		throw;
	} catch (const FlowUiException& exception) {
		if (exception.error().descriptor().category == ErrorCategory::Fatal) {
			detail::terminateForFatalError(exception.error());
		}
		if (exception.error().descriptor().category != ErrorCategory::Local) throw;
		return unexpectedError(exception.error());
	} catch (...) {
		return unexpectedError(makeError(ErrorCode::ResourceCreationFailed, ErrorSite::ActionBind));
	}

	try {
		publishBinding(canonical->name, handle, replacement);
	} catch (const FlowUiException&) {
		(void)recordStorage.removePersistentRecord(handle,
												   detail::storage::ResourceKind::AppActionBinding);
		detail::terminateForFatalError(makeError(
			ErrorCode::ActionPublicationConflict, ErrorSite::ActionPublish,
			descriptor.key.value));
	} catch (...) {
		(void)recordStorage.removePersistentRecord(handle,
												   detail::storage::ResourceKind::AppActionBinding);
		return unexpectedError(makeError(ErrorCode::ResourcePublicationFailed, ErrorSite::ActionPublish));
	}
	return AppActionCall{
		.id = canonical->name,
#if FLOWUI_CONFIG_DEV_MODE
		.debugName = descriptor.key.debugName,
#endif
	};
}

template <typename Result>
ActionResult<Result> AppActions::invokeFor(AppActionCall call) {
	static_assert(!std::is_reference_v<Result> && !std::is_array_v<Result>,
		"FlowUi invokeFor results cannot be references or arrays.");
	static_assert(std::is_void_v<Result> || std::is_nothrow_destructible_v<Result>,
		"FlowUi invokeFor result cleanup must not throw.");
	ActionInvokeError error = ActionInvokeError::Empty;
	const uint64_t resultType = std::is_void_v<Result> ? 0 : detail::typeHash<Result>();
	auto lease = owner_->beginInvocation(
		call, resultType, true, ActionInvocationSource{}, error);
	if (!lease) return ActionResult<Result>{error};

	if constexpr (std::is_void_v<Result>) {
		try {
			lease.header().invokeDiscard(lease.payload());
			lease.noteSuccess(false);
			return ActionResult<void>::success();
		} catch (...) {
			lease.noteException();
			throw;
		}
	} else {
		alignas(Result) std::byte resultStorage[sizeof(Result)];
		Result* result = nullptr;
		try {
			lease.header().invokeResult(lease.payload(), resultStorage);
			result = reinterpret_cast<Result*>(resultStorage);
			ActionResult<Result> output{std::move(*result)};
			std::exchange(result, nullptr)->~Result();
			lease.noteSuccess(false);
			return output;
		} catch (...) {
			if (result) result->~Result();
			lease.noteException();
			throw;
		}
	}
}

/** @} */

} // namespace FlowUi
