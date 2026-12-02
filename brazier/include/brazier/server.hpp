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
#include <thread>
#include <vector>
#include <memory>
#include <atomic>
#include "vendor/Handlers/ENV.hpp"
#include "Database/Queue.hpp"
#include "Database/Cache.hpp"
#include "Router/RouterRegisterer.hpp"
#include "Router/Router.hpp"
#include "Engine.hpp"
#include "Filesystem/Filesystem.hpp"
#include "vendor/ConfigManager.hpp"

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using namespace std::chrono_literals;

namespace brazier {

    class Server {
    private:
        std::unique_ptr<ConfigManager> owned_config_;
        const ConfigManager& config_;
        StorageManager storage_;
        net::io_context io_;
        tcp::acceptor acceptor_;
        unsigned short port_;
        std::string host_;
        std::vector<std::thread> threads_;
        std::unique_ptr<net::executor_work_guard<net::io_context::executor_type>> work_guard_;

        std::atomic<int> connection_count_{ 0 };
        std::atomic<int> total_requests_{ 0 };

        std::thread stats_thread_;
        std::atomic<bool> shutdown_flag_{ false };

    public:
        /**
         * @brief Construct a server using server.host and server.port from config.
         * @param config Configuration that must outlive this server.
         * @throws boost::system::system_error If the endpoint cannot be bound.
         */
        explicit Server(const ConfigManager& config);
        Server(ConfigManager&& config) = delete;
        Server(const ConfigManager&& config) = delete;
        /**
         * @brief Construct a server with an explicit listening endpoint.
         * @param config Configuration that must outlive this server, or nullptr to load an owned config.json.
         * @param host Local address to bind.
         * @param port Listening port, or zero to let the OS choose one.
         * @throws boost::system::system_error If the endpoint cannot be bound.
         */
        Server(const std::string& host, unsigned short port, const ConfigManager* config = nullptr);

        /**
         * @brief Access this server's filesystem driver registry.
         * @return Registry populated during initialization, valid while this server lives.
         */
        const StorageManager& storage() const { return storage_; }

        bool initialize();

        void run();
        void stop();

        unsigned short getPort() const;
        const std::string& getHost() const;

    private:
        void initializeConnections();

        net::awaitable<void> handle_connection(tcp::socket socket);
        net::awaitable<void> accept_loop();
    };
}
