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
     * @brief Asynchronous HTTP/1.1 server.
     *
     * HttpServer owns the common networking infrastructure. Derived servers
     * may override handle_connection() to provide a different protocol layer
     * (for example, TLS in HttpsServer).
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

        void accept_operation_finished();
        void open_listeners();
        void initializeConnections();

        net::awaitable<void> accept_loop(tcp::acceptor& acceptor);
        net::awaitable<void> accept_and_dispatch(tcp::acceptor& acceptor, int worker_begin);

    protected:

        /** @brief Mutex used while waiting for active connections to drain. */
        std::mutex shutdown_mutex_;

        /** @brief Notifies shutdown when active connections have drained. */
        std::condition_variable shutdown_cv_;

        /** @brief Number of currently active client connections. */
        std::atomic<std::uint64_t> connection_count_{ 0 };

        /** @brief Number of successfully parsed requests since start. */
        std::atomic<std::uint64_t> total_requests_{ 0 };

        /** @brief Router shared by HTTP and HTTPS request handlers. */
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
         * @brief Prepares protocol-specific resources before opening listeners.
        */
        virtual void prepare_protocol();

        virtual const char* protocol_name() const noexcept;
        /**
        * @brief Handles an accepted TCP connection.
        *
        * Virtual dispatch lets HttpsServer replace plain HTTP handling with
        * TLS handling while reusing HttpServer's accept loops and worker pool.
        */
        virtual net::awaitable<void> handle_connection(tcp::socket socket);




        class ConnectionSlotGuard {
        public:
            explicit ConnectionSlotGuard(
                std::atomic<std::uint64_t>& counter,
                std::mutex& mutex,
                std::condition_variable& cv) noexcept
                : counter_(counter), mutex_(mutex), cv_(cv) {
            }

            ~ConnectionSlotGuard() {
                counter_.fetch_sub(1, std::memory_order_acq_rel);
                std::lock_guard<std::mutex> lock(mutex_);
                cv_.notify_all();
            }

            ConnectionSlotGuard(const ConnectionSlotGuard&) = delete;
            ConnectionSlotGuard& operator=(const ConnectionSlotGuard&) = delete;
            ConnectionSlotGuard(ConnectionSlotGuard&&) = delete;
            ConnectionSlotGuard& operator=(ConnectionSlotGuard&&) = delete;

        private:
            std::atomic<std::uint64_t>& counter_;
            std::mutex& mutex_;
            std::condition_variable& cv_;
        };



    public:
        virtual ~HttpServer() = default;

        /** @brief Maximum accepted request body size. */
        int max_body_size_ = 1024 * 1024;

        /** @brief Maximum accepted request header size. */
        int max_header_size_ = 8 * 1024;

        /** @brief Server header value included in HTTP responses. */
        std::string server_name_ = "brazier";

        HttpServer(const std::string& host, std::uint16_t port);
        HttpServer(const std::string& host, std::uint16_t port, Router routes);

        void setRouter(Router router);

        /** @brief Initializes common networking, filesystem and backend resources. */
        virtual bool initialize();

        /** @brief Runs the common worker pool and accept loops. */
        virtual void run();

        /** @brief Requests graceful shutdown of the common server infrastructure. */
        virtual void stop();

        std::uint16_t getPort() const;
        const std::string& getHost() const;

        int getMaxConnections() const {
            return static_cast<int>(max_connections_);
        }

        int getMaxBodySize() const {
            return max_body_size_;
        }

        int getMaxHeaderSize() const {
            return max_header_size_;
        }
    };

} // namespace brazier
