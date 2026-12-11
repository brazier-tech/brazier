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
#include <boost/config.hpp>
#include <boost/asio/cancel_after.hpp>

#include <thread>
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>
#include <condition_variable>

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
     * @brief Asynchronous HTTP/1.1 server.
     *
     * Each Server instance owns one or more boost::asio::io_context objects and runs them on the number of threads reported by
     * platform::get_thread_count(). How incoming connections are distributed across those io_contexts depends on the platform:
     *
     * - If SO_REUSEPORT is available, every io_context opens its own acceptor on the same endpoint, and the kernel load-balances new connections.
     * - Otherwise, a single acceptor is opened on the first io_context and accepted sockets are dispatched to workers in round-robin order.
     *
     * A Server has three distinct lifecycle phases:
     *
     * 1. Construction — only stores configuration; no sockets are opened.
     * 2. initialize() — opens, binds, and listens on all acceptors, and establishes optional auxiliary connections (Queue, Cache).
     * 3. run() — spawns accept loops and worker threads, then blocks the calling thread until stop() is called and all workers have exited.
     *
     * Router registration via setRouter() must happen **before** run() is
     * called. Concurrent dispatch of requests (inside run()) and mutation of
     * the router is not synchronized and results in undefined behavior.
     *
     * @par Thread safety
     * - initialize() and setRouter() are not thread-safe; call them from a single thread before run().
     * - run() must be invoked exactly once, from a single thread, and blocks until the server is fully stopped.
     * - stop() is safe to call from any thread, but must not overlap with a concurrent call to initialize(). 
     *   Calling stop() more than once is a no-op after the first invocation.
     */
    class Server {
    private:
        /** @brief Mutex guarding the stats thread condition variable. */
        std::mutex stats_mutex_;

        /** @brief Condition variable to wake up the stats thread during shutdown. */
        std::condition_variable stats_cv_;

        /** @brief Mutex guarding the shutdown condition variable. */
        std::mutex shutdown_mutex_;

        /** @brief Condition variable signaled when a connection closes. */
        std::condition_variable shutdown_cv_;

        /** @brief Outstanding listener closes and accept loops, guarded by shutdown_mutex_ once workers start. */
        std::size_t pending_accept_operations_ = 0;

        /** @brief Records completion of an acceptor close or accept loop and notifies the shutdown waiter when all such operations have finished. */
        void accept_operation_finished();

        /** @brief Number of currently active client connections. */
        std::atomic<std::uint64_t> connection_count_{ 0 };

        /** @brief Number of successfully parsed requests since start. */
        std::atomic<std::uint64_t> total_requests_{ 0 };

        /**
         * @brief io_context instances owned by this server (one per worker).
         *
         * @warning Declared after synchronization primitives to ensure that
         * coroutines destroyed with the contexts can safely access them.
         */
        std::vector<std::unique_ptr<net::io_context>> io_contexts_;

        /**
         * @brief TCP acceptors owned by this server.
         *
         * Contains either one acceptor (round-robin dispatch mode) or one
         * acceptor per io_context (SO_REUSEPORT mode), depending on the
         * platform capabilities detected during initialize().
         */
        std::vector<std::unique_ptr<tcp::acceptor>> acceptors_;

        /**
         * @brief Work guards keeping each io_context alive while run() awaits shutdown.
         *
         * They are reset by stop() so that io_context::run() returns once
         * all pending handlers have drained.
         */
        std::vector<std::unique_ptr<net::executor_work_guard<net::io_context::executor_type>>> work_guards_;

        /** @brief TCP port the server binds to. */
        std::uint16_t port_;

        /** @brief Host/address the server binds to. */
        std::string host_;

        /** @brief Router used to dispatch incoming requests to handlers. */
        Router router_;

        /** @brief Worker threads executing io_context::run() for each io_context. */
        std::vector<std::thread> threads_;

        /** @brief Signals the stats thread to exit. */
        std::atomic<bool> shutdown_flag_{ false };

        /**
         * @brief Set to true once stop() has begun shutting the server down.
         *
         * Also consulted by accept loops to stop accepting new connections.
         * Used to make stop() idempotent.
         */
        std::atomic<bool> shutting_down_{ false };

        /** @brief Maximum number of simultaneous client connections. */
        std::uint64_t max_connections_ = 10000;

        /** @brief Idle timeout applied to keep-alive connections. */
        std::chrono::seconds keep_alive_timeout_{ 60 };

        /**
        * @brief RAII guard managing the lifetime of a connection slot.
        *
        * This guard is responsible for atomically decrementing the active
        * connection counter when a connection handler terminates.
        *
        * It guarantees that the connection limit (`max_connections_`) is reliably
        * maintained even if the handler exits abnormally due to exceptions,
        * socket errors, or forced cancellation (e.g., during `io_context::stop()`).
        *
        * The guard is non-copyable and non-movable to prevent accidental
        * double-decrement of the connection counter.
        *
        * @note The caller is responsible for atomically incrementing and reserving the slot
        * *before* creating the guard. This is done in `accept_loop` / `accept_and_dispatch`.
        */
        class ConnectionSlotGuard {
        public:
            /**
             * @brief Constructs a guard and binds it to the connection counter and shutdown notifier.
             * @param counter Reference to the atomic counter tracking active connections.
             * @param mutex Reference to the shutdown mutex.
             * @param cv Reference to the shutdown condition variable.
             */
            explicit ConnectionSlotGuard(std::atomic<std::uint64_t>& counter, std::mutex& mutex, std::condition_variable& cv) noexcept: counter_(counter), mutex_(mutex), cv_(cv) {}

            /**
             * @brief Destroys the guard, atomically decrementing the connection counter
             * and notifying the shutdown condition variable.
             */
            ~ConnectionSlotGuard() {
                counter_.fetch_sub(1, std::memory_order_acq_rel);
                std::lock_guard<std::mutex> lock(mutex_);
                cv_.notify_all();
            }

            /**
             * @brief Copy constructor is deleted.
             *
             * Copying the guard would lead to multiple guards referencing the same
             * connection slot, resulting in a double-decrement of the counter
             * when both guards are destroyed.
             */
            ConnectionSlotGuard(const ConnectionSlotGuard&) = delete;

            /**
             * @brief Copy assignment operator is deleted.
             *
             * Disabled for the same reason as the copy constructor: to prevent
             * multiple guards from owning (and decrementing) the same slot.
             */
            ConnectionSlotGuard& operator=(const ConnectionSlotGuard&) = delete;

            /**
             * @brief Move constructor is deleted.
             *
             * While moving would theoretically be safe (transferring ownership),
             * it is explicitly disabled here to keep the guard strictly scoped
             * to the lexical block where it was created, avoiding unnecessary
             * complexity in ownership semantics.
             */
            ConnectionSlotGuard(ConnectionSlotGuard&&) = delete;

            /**
             * @brief Move assignment operator is deleted.
             *
             * Disabled for the same reasons as the move constructor.
             */
            ConnectionSlotGuard& operator=(ConnectionSlotGuard&&) = delete;

        private:
            /** @brief Reference to the server's active connection counter. */
            std::atomic<std::uint64_t>& counter_;

            /** @brief Reference to the mutex guarding the shutdown condition variable. */
            std::mutex& mutex_;

            /** @brief Reference to the condition variable signaled when a connection closes. */
            std::condition_variable& cv_;
        };

        std::chrono::seconds keep_alive_timeout_{ 60 };

        int max_body_size_ = 1024 * 1024;
        int max_header_size_ = 8 * 1024;
        int max_connections_ = 10000;

    public:
        /**
         * @brief Constructs an HTTP server without routes.
         * @param host Address on which the server will listen.
         * @param port Port on which the server will listen.
         *
         * No sockets are opened by this constructor. The server is not usable until initialize() has been called. 
         * Routes must be registered with setRouter() before run() is invoked.
         */
        Server(const std::string& host, std::uint16_t port);

        /**
         * @brief Creates an HTTP server with the specified routes.
         * @param host Address on which the server listens.
         * @param port Port on which the server listens.
         * @param routes Router containing the routes used by this server.
         *
         * No sockets are opened by this constructor. The server is not usable until initialize() has been called.
         */
        Server(const std::string& host, std::uint16_t port, Router routes);

        /**
         * @brief Replaces this server's router with the supplied routes.
         * @param router Router to install; the previous one is discarded.
         *
         * Must not be called concurrently with run() or after run() has begun dispatching requests. 
         * Router mutation during request dispatch is undefined behavior.
         */
        void setRouter(Router router);

        /**
         * @brief Opens, binds, and listens on the configured endpoints.
         * @return @c true on success, @c false if initialization failed.
         *
         * Creates one io_context per worker thread, opens an acceptor for each
         * (or a single acceptor in round-robin mode), applies socket options
         * (SO_REUSEADDR, SO_REUSEPORT, TCP_DEFER_ACCEPT), and binds to
         * (host_, port_). Also attempts to connect to the optional Queue and
         * Cache backends; failures there are logged but do not fail initialization.
         *
         * On failure, any partially initialized state is reported via the log;
         * the function returns @c false without throwing.
         *
         * @note Must be called exactly once, from a single thread, before
         * run(). Not thread-safe.
         */
        bool initialize();

        /**
         * @brief Spawns accept loops and worker threads, then blocks until shutdown completes.
         *
         * On entry, spawns the accept coroutine(s) on the appropriate
         * io_context(s) and starts one worker thread per io_context, each
         * calling brazier::Engine::init() followed by io_context::run().
         * The calling thread logs statistics until stop() signals shutdown,
         * waits for active connections up to the deadline, then joins all workers.
         *
         * If an Asio handler throws, its worker logs the exception and resumes
         * processing queued handlers on the same io_context.
         *
         * @note run() must be invoked at most once and from a single thread.
         * To stop the server, call stop() from another thread; 
         * run() will return once shutdown has completed.
         */
        void run();

        /**
         * @brief Requests a graceful shutdown of the server.
         *
         * Signals run() to close the acceptors on their owning executors and drain active connections.
         * Returns without waiting for active handlers, including the caller.
         * Idempotent: subsequent calls after the first are no-ops.
         *
         * stop() does not join worker threads created by run(); callers that
         * invoked run() in a separate thread must join that thread themselves
         * to ensure all workers have finished before destroying the Server.
         *
         * Safe to call from any thread. Must not be called concurrently with initialize().
         */
        void stop();

        /**
         * @brief Returns the TCP port the server is configured to bind to.
         * @return The port passed to the constructor.
         */
        std::uint16_t getPort() const;

        /**
         * @brief Returns the host/address the server is configured to bind to.
         * @return The host string passed to the constructor.
         */
        const std::string& getHost() const;

        int getMaxConnections() const { return max_connections_; }
        int getMaxBodySize()    const { return max_body_size_; }
        int getMaxHeaderSize()  const { return max_header_size_; }

    private:
        /** @brief Opens per-worker listeners or falls back to one round-robin listener. */
        void open_listeners();

        /**
         * @brief Establishes connections to the optional Queue and Cache backends.
         *
         * Both connections are best-effort: failures are logged but do not prevent the server from serving HTTP traffic.
         */
        void initializeConnections();

        /**
         * @brief Coroutine handling a single accepted client connection.
         * @param socket Accepted TCP socket, taken by value.
         *
         * Reads requests in a keep-alive loop, dispatches each one through router_.handle_request(), and writes the response. 
         * Enforces the idle timeout and decrements connection_count_ on exit, regardless of how the coroutine terminates.
         */
        net::awaitable<void> handle_connection(tcp::socket socket);

        /**
         * @brief Coroutine accepting connections on one acceptor.
         * @param acceptor Acceptor bound to the server endpoint.
         *
         * Used in SO_REUSEPORT mode, where each worker io_context has its own acceptor. 
         * Spawns handle_connection() for each accepted socket.
         * Exits when shutting_down_ is set or the acceptor is closed.
         */
        net::awaitable<void> accept_loop(tcp::acceptor& acceptor);

        /**
         * @brief Coroutine accepting connections and dispatching them round-robin across worker io_contexts.
         * @param acceptor Acceptor bound to the server endpoint.
         * @param worker_begin Index of the first worker io_context that may receive connections.
         *
         * Used in round-robin mode (no SO_REUSEPORT). 
         * Each accepted socket is constructed on the io_context chosen for it, 
         * and handle_connection() is spawned on that io_context.
         */
        net::awaitable<void> accept_and_dispatch(tcp::acceptor& acceptor, int worker_begin);
    };
}