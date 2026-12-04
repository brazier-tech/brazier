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

#include "WSRoute.hpp"
#include <vector>
#include <memory>

namespace brazier {

    /**
     * @brief Provides the process-wide WebSocket route table and global handlers.
     *
     * Access the single shared router through instance(). Routes and handlers
     * registered here are shared by all WebSocketServer instances.
     */
    class WebSocketRouter {
    public:
        /** @brief Returns the process-wide WebSocketRouter instance. */
        static WebSocketRouter& instance();

        /**
         * @brief Adds a WebSocket route to the shared route table.
         * @param path Route path pattern.
         * @param handler Callback invoked when a connection matches the route.
         *
         * Routes are searched in registration order; the first matching route
         * is returned by find_route().
         */
        void add_route(const std::string& path, WebSocketRoute::ConnectHandler handler);

        /**
         * @brief Finds the first WebSocket route matching a request target.
         * @param target Request target; query strings are ignored for matching.
         * @param outParams Receives extracted path parameters on a match.
         * @return Pointer to the matching route, or nullptr if none matches.
         */
        WebSocketRoute* find_route(const std::string& target, Params& outParams);

        /**
         * @brief Replaces the process-wide fallback text-message handler.
         * @param handler Handler used when a route has no text-message handler.
         */
        void set_global_message_handler(WebSocketSession::MessageHandler handler);
        /**
         * @brief Replaces the process-wide fallback binary-message handler.
         * @param handler Handler used when a route has no binary-message handler.
         */
        void set_global_binary_handler(WebSocketSession::BinaryHandler handler);
        /**
         * @brief Replaces the process-wide close handler.
         * @param handler Handler invoked when a WebSocket session closes.
         *
         * When a route matches, this handler is called in addition to any
         * route-specific close handler.
         */
        void set_global_close_handler(WebSocketSession::CloseHandler handler);
        /**
         * @brief Replaces the process-wide fallback error handler.
         * @param handler Handler used when a route has no error handler.
         */
        void set_global_error_handler(WebSocketSession::ErrorHandler handler);

        /** @brief Returns the process-wide fallback text-message handler. */
        WebSocketSession::MessageHandler get_global_message_handler() const;
        /** @brief Returns the process-wide fallback binary-message handler. */
        WebSocketSession::BinaryHandler get_global_binary_handler() const;
        /** @brief Returns the process-wide close handler. */
        WebSocketSession::CloseHandler get_global_close_handler() const;
        /** @brief Returns the process-wide fallback error handler. */
        WebSocketSession::ErrorHandler get_global_error_handler() const;

        /**
         * @brief Removes all registered WebSocket routes.
         *
         * This does not clear the process-wide fallback handlers.
         */
        void clear();

    private:
        WebSocketRouter() = default;

        std::vector<WebSocketRoute> routes_;

        WebSocketSession::MessageHandler global_message_handler_;
        WebSocketSession::BinaryHandler global_binary_handler_;
        WebSocketSession::CloseHandler global_close_handler_;
        WebSocketSession::ErrorHandler global_error_handler_;
    };

}