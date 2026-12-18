#pragma once

/** @file
 * @brief Public AgenticLocalTransport declarations for optional development services.
 */
#include "FlowUi/Public/Core/BootStrap/configuration/BuildConfig.hpp"
#if FLOWUI_CONFIG_AGENTIC_WORKFLOW

#include "devSystems/devAgenticWorkflow/AgenticJson.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace FlowUi::devSystems::agentic {

/**
 * @brief Owner-private local endpoint settings.
 *
 * The nonce authenticates one application run.
 */
struct AgenticLocalEndpoint {
	/** @brief Local socket or named-pipe address for exactly one application run. */
	std::string endpoint{};
	/**
	 * @brief Immutable application run identity, separate from job and capture identities.
	 */
	std::string run_id{};
	/** @brief Owner-private authentication nonce bound to exactly one application run. */
	std::string nonce{};
	/** @brief Bounded command transport wait, in milliseconds. */
	std::uint64_t timeout_ms = 2000;
	/** @brief Maximum local request or response message size, in bytes. */
	std::size_t maximum_message_bytes = 1024u * 1024u;
};

/** @brief Handlers may wait concurrently on eight transport workers; mutations run at a safe point. */
using AgenticLocalHandler = std::function<Json(const Json&)>;

/**
 * @brief Serve bounded commands on an owner-private endpoint independent of MCP and standard
 * output.
 *
 * Serialize start, stop and destruction on the owning thread. Handlers execute on workers.
 */
class AgenticLocalServer {
public:
	/** @brief Construct a dormant server; call start() to create an endpoint. */
	AgenticLocalServer();
	/** @brief Stop admission and join worker threads before releasing callbacks. */
	~AgenticLocalServer();
	/** The endpoint and worker threads belong to one server. */
	AgenticLocalServer(const AgenticLocalServer&) = delete;
	/** A server cannot adopt another server’s workers by copy. */
	AgenticLocalServer& operator=(const AgenticLocalServer&) = delete;

	/** @brief Start one local socket or eight named-pipe instances. Existing endpoints are never replaced.
	 */
	[[nodiscard]] Status start(const AgenticLocalEndpoint& endpoint,
							   AgenticLocalHandler handler) noexcept;
	/**
	 * @brief Stop admission, interrupt pending input and join workers before releasing the handler.
	 *
	 * A handler cannot join its own worker. That call returns Busy and the owner must stop the
	 * server after the handler returns. Keep the server alive through all handler calls.
	 */
	[[nodiscard]] Status stop() noexcept;
	/** @brief Return whether this server is accepting connections. */
	[[nodiscard]] bool running() const noexcept;

private:
	struct Impl;
	std::unique_ptr<Impl> impl_;
};

/** @brief Authenticate the selected run and send exactly once over local IPC.
 * A transport error or timeout after sending does not establish that the command was not
 * executed. Inspect its job/receipt, or retry with the same explicit idempotency key where
 * supported; this transport never redispatches automatically. */
[[nodiscard]] Result<Json> send_local_command(const AgenticLocalEndpoint& endpoint,
											  const Json& request) noexcept;

} // namespace FlowUi::devSystems::agentic

#endif // FLOWUI_CONFIG_AGENTIC_WORKFLOW
