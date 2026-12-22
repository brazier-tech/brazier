/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/cancel_after.hpp>
#include <boost/config.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <thread>
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>
#include <condition_variable>
#include <chrono>
#include <string>
#include <utility>

#include "vendor/Handlers/ENV.hpp"
#include "Database/Queue.hpp"
#include "Database/Cache.hpp"
#include "Router/RouterRegisterer.hpp"
#include "Router/Router.hpp"
#include "Engine.hpp"
#include "Filesystem/Filesystem.hpp"
#include "vendor/ConfigManager.hpp"
#include "Platform/SystemInfo.hpp"
#include "Platform/SocketOptions.hpp"

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using namespace std::chrono_literals;

namespace brazier {

    /**
     * @brief Asynchronous HTTP server with request routing and connection management.
     *
     * HttpServer provides the common server functionality for accepting HTTP
     * connections, dispatching requests through a Router, managing worker
     * threads, and tracking connection and request statistics.
     */
    class HttpServer {
    private:
        /** @brief Mutex guarding the statistics condition variable. */
        std::mutex stats_mutex_;

        /** @brief Wakes the statistics loop during shutdown. */
        std::condition_variable stats_cv_;

        /** @brief Signals the statistics loop to exit. */
        std::atomic<bool> shutdown_flag_{ false };

        /** @brief Outstanding listener closes and accept loops. */
        std::size_t pending_accept_operations_ = 0;

        /** @brief I/O contexts owned by this server, one per worker. */
        std::vector<std::unique_ptr<net::io_context>> io_contexts_;

        /** @brief TCP acceptors owned by this server. */
        std::vector<std::unique_ptr<tcp::acceptor>> acceptors_;

        /** @brief Work guards keeping each I/O context alive until shutdown. */
        std::vector<std::unique_ptr<
            net::executor_work_guard<net::io_context::executor_type>>> work_guards_;

        /** @brief Worker threads executing io_context::run(). */
        std::vector<std::thread> threads_;

        /** @brief Mutex used while waiting for active connections to drain. */
        std::mutex shutdown_mutex_;

        /** @brief Notifies shutdown when active connections have drained. */
        std::condition_variable shutdown_cv_;

        /** @brief Number of currently active client connections. */
        std::atomic<std::uint64_t> connection_count_{ 0 };

        /** @brief Number of successfully parsed requests since start. */
        std::atomic<std::uint64_t> total_requests_{ 0 };

        /** @brief Router used to dispatch incoming HTTP requests. */
        Router router_;

        /** @brief Set once stop() has begun shutting down the server. */
        std::atomic<bool> shutting_down_{ false };

        /** @brief Maximum number of simultaneous client connections. */
        std::uint64_t max_connections_ = 10000;

        /** @brief Idle timeout applied to keep-alive connections. */
        std::chrono::seconds keep_alive_timeout_{ 60 };

        /** @brief TCP port the server binds to. */
        std::uint16_t port_;

        /** @brief Host/address the server binds to. */
        std::string host_;

        /**
         * @brief Marks one asynchronous accept operation as finished.
         *
         * Updates the count of accept-related operations that are still
         * outstanding. Shutdown can use this count to determine when listener
         * cancellation and accept-loop completion have finished.
         */
        void accept_operation_finished();

        /**
         * @brief Opens the configured TCP listeners.
         *
         * Creates the TCP acceptors needed by this server and prepares them to
         * receive incoming client connections on the configured endpoint(s).
         */
        void open_listeners();

        /**
         * @brief Initializes the resources used to manage client connections.
         *
         * Prepares the server-side connection-management state used by the
         * accept and connection-handling routines. This is separate from
         * accepting a socket: it prepares the infrastructure those routines
         * rely on.
         */
        void initializeConnections();

        /**
         * @brief Runs the asynchronous accept cycle for a TCP listener.
         *
         * Waits for incoming client connections on the supplied acceptor and
         * participates in the server's connection-dispatch process. The
         * coroutine remains active while the listener's accept loop is running.
         *
         * @param acceptor Open TCP acceptor from which client connections are accepted.
         */
        net::awaitable<void> accept_loop(tcp::acceptor& acceptor);

        /**
         * @brief Accepts client sockets and distributes them across worker contexts.
         *
         * Uses the supplied listener to receive connections and the worker
         * contexts owned by the server to schedule their handling. The
         * starting worker index allows callers to begin dispatch at a chosen
         * position in the worker-context collection.
         *
         * @param acceptor Open TCP acceptor used to receive client connections.
         * @param worker_begin Index of the first worker context considered for dispatch.
         */
        net::awaitable<void> accept_and_dispatch(tcp::acceptor& acceptor, int worker_begin);

        /**
         * @brief Handles one accepted client connection.
         *
         * Common connection-handling entry point shared by all protocols.
         * Reserves an active-connection slot, applies TCP socket options
         * (no-delay and keep-alive), and delegates the protocol-specific
         * processing to serve_client(). All exceptions raised during
         * handling are caught and logged using protocol_name() so that
         * diagnostics correctly identify the protocol.
         *
         * @param socket TCP socket representing the accepted client connection.
         * @return Awaitable operation that completes when handling this
         *         connection has finished.
         */
        net::awaitable<void> handle_connection(tcp::socket socket);

        /**
         * @brief Loads common HTTP/server settings from the global configuration.
         *
         * Reads shared settings that belong to the HTTP server layer, such as
         * keep-alive timeout and the server header value. Protocol-specific
         * settings (such as TLS options or HSTS) are loaded separately by
         * derived classes in their prepare_protocol() overrides.
         */
        void load_common_config_from_global();

        /**
         * @brief Loads request-size limits or calculates suitable defaults.
         *
         * Updates the maximum accepted HTTP body and header sizes using the
         * configured values when available. When limits need to be derived,
         * the calculation helpers use system memory and the maximum
         * simultaneous connection count. Testing overrides can force specific
         * values for both the connection count and request-size limits.
         */
        void load_limits_from_config();

        /**
         * @brief Calculates the maximum allowed HTTP request-body size.
         *
         * Derives a per-request body limit from the available memory and the
         * configured maximum number of concurrent connections.
         *
         * @param ram_mb Available system memory, in megabytes.
         * @param max_conn Maximum number of simultaneous client connections.
         * @return Calculated request-body limit in bytes.
         */
        static int compute_max_body_size(int ram_mb, std::uint64_t max_conn);

        /**
         * @brief Calculates the maximum allowed HTTP request-header size.
         *
         * Derives a per-request header limit from the available memory and the
         * configured maximum number of concurrent connections.
         *
         * @param ram_mb Available system memory, in megabytes.
         * @param max_conn Maximum number of simultaneous client connections.
         * @return Calculated request-header limit in bytes.
         */
        static int compute_max_header_size(int ram_mb, std::uint64_t max_conn);

    protected:

        /**
         * @brief Releases a reserved connection slot automatically on scope exit.
         *
         * This RAII guard keeps references to the active-connection counter
         * and its shutdown notification objects. When the guard is destroyed,
         * it decrements the counter and notifies threads waiting for active
         * connections to drain. Copying and moving are disabled so that the
         * same reserved slot cannot be released more than once.
         */
        class ConnectionSlotGuard {
        public:
            /**
             * @brief Acquires responsibility for releasing a connection slot.
             * @param counter Atomic active-connection counter to decrement on destruction.
             * @param mutex Mutex protecting the associated condition variable.
             * @param cv Condition variable notified when the slot is released.
             */
            explicit ConnectionSlotGuard(std::atomic<std::uint64_t>& counter, std::mutex& mutex, std::condition_variable& cv) noexcept : counter_(counter), mutex_(mutex), cv_(cv) {}

            /**
             * @brief Releases the reserved connection slot and wakes shutdown waiters.
             *
             * Atomically decrements the active-connection counter, then locks
             * the associated mutex and notifies all threads waiting on the
             * condition variable. This allows graceful shutdown to recheck
             * whether active connections have drained.
             */
            ~ConnectionSlotGuard() {
                counter_.fetch_sub(1, std::memory_order_acq_rel);std::lock_guard<std::mutex> lock(mutex_);cv_.notify_all();
            }

            /** @brief Copy construction is disabled to preserve single ownership. */
            ConnectionSlotGuard(const ConnectionSlotGuard&) = delete;
            /** @brief Copy assignment is disabled to preserve single ownership. */
            ConnectionSlotGuard& operator=(const ConnectionSlotGuard&) = delete;
            /** @brief Move construction is disabled to preserve the guard's references. */
            ConnectionSlotGuard(ConnectionSlotGuard&&) = delete;
            /** @brief Move assignment is disabled to preserve the guard's references. */
            ConnectionSlotGuard& operator=(ConnectionSlotGuard&&) = delete;

        private:
            /** @brief Active-connection counter decremented when the guard is destroyed. */
            std::atomic<std::uint64_t>& counter_;

            /** @brief Mutex used to synchronize the connection-drained notification. */
            std::mutex& mutex_;

            /** @brief Condition variable notified after the connection slot is released. */
            std::condition_variable& cv_;
        };

        /**
         * @brief Prepares protocol-specific resources before opening listeners.
         *
         * Provides an initialization hook for protocol implementations derived
         * from HttpServer. A derived server can use it to configure resources
         * required by its protocol before the TCP listeners begin accepting
         * connections. HttpsServer, for example, uses this stage to prepare
         * its TLS configuration.
         */
        virtual void prepare_protocol();

        /**
         * @brief Returns the name of the protocol served by this instance.
         * @return Null-terminated protocol name.
         */
        virtual const char* protocol_name() const noexcept;

        /**
         * @brief Handles one accepted client connection at the protocol level.
         *
         * Protocol-specific hook invoked by handle_connection() after the
         * connection slot is reserved and TCP socket options are applied.
         * The base implementation processes plain HTTP traffic via
         * process_requests() and then shuts down the socket. Derived
         * implementations can wrap the socket with a protocol layer (such
         * as TLS), perform a protocol handshake, invoke the shared HTTP
         * loop via process_requests(), and perform protocol shutdown.
         *
         * @param socket Accepted TCP socket for the client connection.
         * @return Awaitable operation that completes when the connection
         *         handler finishes or the connection is closed.
         */
        virtual net::awaitable<void> serve_client(tcp::socket socket);

        /**
         * @brief Adds protocol-specific response headers.
         *
         * Called by process_requests() before each response is written to
         * the stream. The base implementation does nothing. Derived classes
         * can override this hook to add headers specific to their protocol,
         * such as Strict-Transport-Security on HTTPS responses.
         *
         * @param res Response under construction.
         */
        virtual void add_protocol_headers(http::response<http::string_body>& res) {}

        /**
         * @brief Runs the shared HTTP request/response loop over the given stream.
         *
         * Reads HTTP requests using bounded body and header sizes, dispatches
         * them through the router, injects protocol-specific headers via
         * add_protocol_headers(), and writes responses back to the stream.
         * The loop continues while keep-alive is active and the server is not
         * shutting down. An idle timer enforces keep_alive_timeout_ by closing
         * the underlying socket. When the body or header size limits are
         * exceeded, a 413 or 431 response is sent before the loop exits.
         *
         * @param stream Asynchronous stream (plain socket or TLS stream)
         *               carrying HTTP traffic.
         * @return Awaitable operation that completes when the loop ends.
         */
        template<typename Stream>
        net::awaitable<void> process_requests(Stream& stream);

    public:
        /**
         * @brief Destroys the server object.
         */
        virtual ~HttpServer() = default;

        /** @brief Maximum accepted request body size. */
        int max_body_size_ = 1024 * 1024;

        /** @brief Maximum accepted request header size. */
        int max_header_size_ = 8 * 1024;

        /** @brief Server header value included in HTTP responses. */
        std::string server_name_ = "brazier";

        /**
         * @brief Constructs an HTTP server bound to the specified host and port.
         * @param host Host address or interface to bind to.
         * @param port TCP port to bind to.
         */
        HttpServer(const std::string& host, std::uint16_t port);
        /**
         * @brief Constructs an HTTP server with an initial router.
         * @param host Host address or interface to bind to.
         * @param port TCP port to bind to.
         * @param routes Router containing the initial route registrations.
         */
        HttpServer(const std::string& host, std::uint16_t port, Router routes);

        /**
         * @brief Replaces the router used to dispatch incoming HTTP requests.
         *
         * The supplied Router becomes the server's route registry and is used
         * when subsequent requests are matched to handlers.
         *
         * @param router Router containing the route registrations to use.
         */
        void setRouter(Router router);

        /**
         * @brief Initializes the HTTP server and its configured dependencies.
         *
         * Prepares the common server infrastructure required by run(),
         * including the configured server resources and networking state.
         * Protocol-specific preparation is delegated to prepare_protocol(),
         * allowing derived servers to initialize their own requirements.
         * The server should be initialized successfully before run() is called.
         *
         * @return true if initialization succeeds; otherwise false.
         */
        virtual bool initialize();

        /**
         * @brief Starts the HTTP server and runs its asynchronous I/O workers.
         *
         * Starts the worker threads that execute the server's I/O contexts and
         * allows the accept and connection-handling coroutines to make progress.
         * This function blocks while the server's I/O context is running; call
         * stop() to request shutdown.
         */
        virtual void run();

        /**
         * @brief Requests graceful shutdown of the server infrastructure.
         *
         * Signals the server to stop its normal accepting/processing activity
         * and coordinates shutdown of the listeners, worker contexts and
         * connection-tracking mechanisms. The shutdown synchronization objects
         * are used to wake threads waiting for asynchronous operations or
         * active connections to finish.
         */
        virtual void stop();

        /**
         * @brief Returns the local TCP port configured for this server.
         * @return Configured server port.
         */
        std::uint16_t getPort() const;
        /**
         * @brief Returns the local address configured for this server.
         * @return Constant reference to the configured server address.
         */
        const std::string& getHost() const;

        /**
         * @brief Returns the configured maximum number of simultaneous connections.
         * @return Maximum connection count, converted to int.
         */
        int getMaxConnections() const {
            return static_cast<int>(max_connections_);
        }

        /**
         * @brief Returns the maximum accepted HTTP request body size.
         * @return Maximum body size in bytes.
         */
        int getMaxBodySize() const {
            return max_body_size_;
        }

        /**
         * @brief Returns the maximum accepted HTTP request header size.
         * @return Maximum header size in bytes.
         */
        int getMaxHeaderSize() const {
            return max_header_size_;
        }
    };

    // ---------------------------------------------------------------------
    // Template definition (must be visible where instantiated).
    // ---------------------------------------------------------------------
    template<typename Stream>
    net::awaitable<void> HttpServer::process_requests(Stream& stream) {
        std::optional<http::request_parser<http::string_body>> parser;
        http::response<http::string_body> res;
        beast::flat_buffer buffer;

        bool keep_alive = true;

        net::steady_timer idle_timer(co_await net::this_coro::executor);

        bool timed_out = false;

        auto reset_timer = [&]() {
            idle_timer.expires_after(keep_alive_timeout_);
            idle_timer.async_wait([&](beast::error_code ec) {
                if (!ec) {
                    timed_out = true;
                    beast::error_code ignore;
                    beast::get_lowest_layer(stream).close(ignore);
                }
                });
            };

        reset_timer();

        while (keep_alive && !timed_out) {
            parser.emplace();

            parser->body_limit(static_cast<std::uint64_t>(max_body_size_));
            parser->header_limit(static_cast<std::uint32_t>(max_header_size_));

            beast::error_code ec;
            co_await http::async_read(stream, buffer, *parser,
                net::redirect_error(net::use_awaitable, ec));

            if (ec == http::error::body_limit) {
                http::response<http::string_body> err{ http::status::payload_too_large, 11 };

                err.set(http::field::content_type, "text/plain");
                err.set(http::field::connection, "close");
                err.set(http::field::server, server_name_);
                err.body() = "Payload too large";
                add_protocol_headers(err);
                err.prepare_payload();

                beast::error_code write_ec;
                co_await http::async_write(stream, err, net::redirect_error(net::use_awaitable, write_ec));
                break;
            }

            if (ec == http::error::header_limit) {
                http::response<http::string_body> err{ http::status::request_header_fields_too_large, 11 };

                err.set(http::field::content_type, "text/plain");
                err.set(http::field::connection, "close");
                err.set(http::field::server, server_name_);
                err.body() = "Header too large";
                add_protocol_headers(err);
                err.prepare_payload();

                beast::error_code write_ec;
                co_await http::async_write(stream, err, net::redirect_error(net::use_awaitable, write_ec));
                break;
            }

            if (ec == http::error::end_of_stream)
                break;

            if (ec)
                break;

            reset_timer();

            http::request<http::string_body> req = parser->release();
            total_requests_.fetch_add(1, std::memory_order_relaxed);
            keep_alive = req.keep_alive();

            res.clear();
            res.version(req.version());
            res.keep_alive(keep_alive);
            res.set(http::field::server, server_name_);

            try {
                co_await router_.handle_request(req, res);
            }
            catch (const std::exception& e) {
                Logger::log(std::string(protocol_name()) + " router error: " + std::string(e.what()), "ERROR");

                res.result(http::status::internal_server_error);

                res.set(http::field::content_type, "application/json");

                res.body() = R"({"error":"internal server error"})";

                keep_alive = false;
            }

            if (shutting_down_.load(std::memory_order_acquire)) {
                keep_alive = false;
                res.keep_alive(false);
            }

            res.keep_alive(keep_alive);
            res.set(http::field::connection, keep_alive ? "keep-alive" : "close");
            add_protocol_headers(res);

            if (res.body().empty() && res.count(http::field::content_length) == 0) {
                res.content_length(0);
            }
            else if (!res.body().empty() && res.count(http::field::content_length) == 0) {
                res.content_length(res.body().size());
            }

            res.prepare_payload();

            ec.clear();
            co_await http::async_write(stream, res, net::redirect_error(net::use_awaitable, ec));

            if (ec)
                break;

            buffer.consume(buffer.size());

            if (!keep_alive)
                break;
        }

        idle_timer.cancel();
    }

}