#pragma once

/** @file
 * @brief Public AgenticCommands declarations for optional development services.
 */
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW

#include "devSystems/devAgenticWorkflow/AgenticJson.hpp"

#include <filesystem>
#include <functional>
#include <span>

namespace FlowUi::devSystems::agentic {

/** @brief Stable operation classification shared by CLI, local IPC and the MCP adapter. */
enum class AgenticCommandAccess : std::uint8_t {
	read, /**< Read retained or declared state. */
	collect, /**< Admit bounded evidence collection. */
	mutate, /**< Request explicitly permitted application mutation. */
	administer /**< Manage evidence store or service administration. */
};

/**
 * @brief Fixed operation, access policy and limits shared by command handlers.
 *
 * The registry provides these declarations from static storage. Handlers cannot select arbitrary
 * executables or file readers.
 */
struct AgenticCommandDescriptor {
	/** @brief Static command operation name used by CLI and protocol adapters. */
	std::string_view operation;
	/** @brief Command description borrowed from the static registry. */
	std::string_view description;
	/** @brief Capability name required to dispatch this command. */
	std::string_view capability;
	/** @brief Default bounded command response size, in bytes. */
	std::uint32_t default_maximum_bytes = 65536;
	/** @brief Bounded command transport wait, in milliseconds. */
	std::uint32_t timeout_ms = 2000;
	/** @brief Operation permission class used by command dispatch. */
	AgenticCommandAccess access = AgenticCommandAccess::read;
	/** @brief Whether this command needs an authenticated live application endpoint. */
	bool requires_live_app = false;
};

/** @brief Decoded request owning the strings used by asynchronous handlers. */
struct AgenticCommandRequest {
	/**
	 * @brief Owned request or semantic action arguments; callback objects are never serialized.
	 */
	Json arguments = Json::make_object();
	/** @brief Caller retry and response correlation identity. */
	std::string request_id;
	/** @brief Owned command operation name validated against the registry. */
	std::string operation;
};

/** @brief Versioned JSON result and the documented CLI exit code. */
struct AgenticCommandResponse {
	/** @brief Owned versioned command response, including transport status and result. */
	Json envelope;
	/** @brief CLI process exit code associated with the versioned response. */
	int exit_code = 0;
};

/** @brief Invoke the selected run’s command handler through authenticated local IPC. */
using AgenticLiveCommandHandler = std::function<Result<Json>(const AgenticCommandRequest&)>;

/**
 * @brief Offline dependencies and an optional live endpoint.
 *
 * The context owns no runtime or GPU state.
 */
struct AgenticCommandContext {
	/** @brief Evidence store root used by offline command handling. */
	std::filesystem::path store_root;
	/** @brief Installed semantic knowledge pack root used by offline command handling. */
	std::filesystem::path knowledge_path;
	/**
	 * @brief Optional matching source checkout root used for provenance or knowledge validation.
	 */
	std::filesystem::path source_root;
	/** @brief Working directory used for explicitly bounded offline command operations. */
	std::filesystem::path workspace;
	/**
	 * @brief Optional authenticated command callback for the selected run. The application remains
	 * externally owned.
	 */
	AgenticLiveCommandHandler live_handler;
};

/** @brief Return every implemented operation's single authoritative descriptor. */
[[nodiscard]] std::span<const AgenticCommandDescriptor> agentic_command_registry() noexcept;
/** @brief Decode and validate the bounded common request envelope. */
[[nodiscard]] Result<AgenticCommandRequest> decode_command_request(const Json& value) noexcept;
/** @brief Validate finite interaction/action command arguments before defaults or runtime side effects. */
[[nodiscard]] Status
validate_interaction_command_arguments(const AgenticCommandRequest& request) noexcept;
/** @brief Encode a validated request without exposing C++ callbacks or layout details. */
[[nodiscard]] Json encode_command_request(const AgenticCommandRequest& request);
/** @brief Construct a small successful response, also usable by safe-point live handlers. */
[[nodiscard]] Json command_success(const AgenticCommandRequest& request, Json result,
								   std::string_view operation_status = "completed");
/** @brief Construct an explicit failure response with a stable machine-readable reason. */
[[nodiscard]] Json command_failure(const AgenticCommandRequest& request, int exit_code,
								   std::string_view code, std::string_view message);
/** @brief Dispatch through the same registry for CLI and every protocol adapter. */
[[nodiscard]] AgenticCommandResponse
execute_agentic_command(const AgenticCommandContext& context,
						const AgenticCommandRequest& request) noexcept;

/** @brief Quote one argv entry according to the Windows C runtime command-line rules. */
[[nodiscard]] std::string quote_windows_argument(std::string_view argument);
#ifdef _WIN32
/**
 * @internal
 * Windows launch monitor for an owner-private, single-use configuration. Only the detached launcher
 * calls this entry point.
 * @endinternal
 */
[[nodiscard]] Status
run_agentic_launch_supervisor(const std::filesystem::path& configuration) noexcept;
#endif

} // namespace FlowUi::devSystems::agentic

#endif // FLOWUI_CONFIG_AGENTIC_WORKFLOW
