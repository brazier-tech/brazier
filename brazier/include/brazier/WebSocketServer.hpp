/*
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Gleb Safyannikov
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of brazier.
 *
 * brazier is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * brazier is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with brazier; if not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/websocket.hpp>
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
#include <brazier/log/Logger.hpp>
#include "vendor/WebSocket/WebSocketSession.hpp"
#include "vendor/WebSocket/WebSocketManager.hpp"
#include "Router/WSRouter.hpp"

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using namespace std::chrono_literals;

namespace brazier {

    /**
     * @brief Accepts WebSocket connections using the shared WebSocketRouter.
     *
     * Routes and global handlers configured through this server are stored in
     * the process-wide WebSocketRouter singleton and are shared with other
     * WebSocketServer instances.
     */
    class WebSocketServer {
    private:
        net::io_context io_;
        tcp::acceptor acceptor_;
        unsigned short port_;
        std::string host_;
        std::vector<std::thread> threads_;
        std::unique_ptr<net::executor_work_guard<net::io_context::executor_type>> work_guard_;
        std::atomic<int> connection_count_{ 0 };

    public:
        /**
         * @brief Creates a WebSocket server bound to the specified address.
         * @param host Local address on which the server listens.
         * @param port TCP port on which the server listens.
         */
        WebSocketServer(const std::string& host, unsigned short port);

        bool initialize();
        void run();
        void stop();

        WebSocketManager& get_websocket_manager();

        /**
         * @brief Sets the process-wide fallback text-message handler.
         * @param handler Callback used when a route has no text-message handler.
         */
        void set_websocket_message_handler(WebSocketSession::MessageHandler handler);
        /**
         * @brief Sets the process-wide fallback binary-message handler.
         * @param handler Callback used when a route has no binary-message handler.
         */
        void set_websocket_binary_handler(WebSocketSession::BinaryHandler handler);
        /**
         * @brief Sets the process-wide close handler.
         * @param handler Callback invoked when a WebSocket session closes.
         *
         * This is called in addition to a route-specific close handler when
         * a route matches.
         */
        void set_websocket_close_handler(WebSocketSession::CloseHandler handler);
        /**
         * @brief Sets the process-wide fallback error handler.
         * @param handler Callback used when a route has no error handler.
         */
        void set_websocket_error_handler(WebSocketSession::ErrorHandler handler);

        /**
         * @brief Registers a WebSocket route in the shared router.
         * @param path Route path pattern.
         * @param handler Callback invoked when a connection matches the route.
         */
        void add_route(const std::string& path, WebSocketRoute::ConnectHandler handler);

        /**
         * @brief Sets a route-specific text-message handler.
         * @param path Path used to find the registered route.
         * @param handler Handler to assign.
         * @return Pointer to the matching route, or nullptr if no route matches.
         */
        WebSocketRoute* set_route_message_handler(const std::string& path, WebSocketSession::MessageHandler handler);

        /**
         * @brief Sets a route-specific binary-message handler.
         * @param path Path used to find the registered route.
         * @param handler Handler to assign.
         * @return Pointer to the matching route, or nullptr if no route matches.
         */
        WebSocketRoute* set_route_binary_handler(const std::string& path, WebSocketSession::BinaryHandler handler);

        /**
         * @brief Sets a route-specific close handler.
         * @param path Path used to find the registered route.
         * @param handler Handler to assign.
         * @return Pointer to the matching route, or nullptr if no route matches.
         */
        WebSocketRoute* set_route_close_handler(const std::string& path, WebSocketSession::CloseHandler handler);

        /**
         * @brief Sets a route-specific error handler.
         * @param path Path used to find the registered route.
         * @param handler Handler to assign.
         * @return Pointer to the matching route, or nullptr if no route matches.
         */
        WebSocketRoute* set_route_error_handler(const std::string& path, WebSocketSession::ErrorHandler handler);

    private:
        std::string extract_path(const http::request<http::string_body>& req);
        net::awaitable<void> handle_websocket(tcp::socket socket);
        net::awaitable<void> handle_connection(tcp::socket socket);
        net::awaitable<void> accept_loop();
    };

}