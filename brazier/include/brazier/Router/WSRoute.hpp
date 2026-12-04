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

#include <regex>
#include <string>
#include <vector>
#include <functional>
#include <memory>
#include <unordered_map>
#include "../vendor/WebSocket/WebSocketSession.hpp"

namespace brazier {

    /** @brief Named path-parameter values extracted while matching a WebSocket route. */
    using Params = std::unordered_map<std::string, std::string>;

    /**
     * @brief Represents a WebSocket route and its connection/message handlers.
     *
     * Path parameters use ':'-prefixed path segments and are supplied to the
     * connect handler when a matching WebSocket connection is established.
     */
    class WebSocketRoute {
    public:
        /** @brief Callback invoked when a WebSocket connection matches this route. */
        using ConnectHandler = std::function<void(std::shared_ptr<WebSocketSession>, const Params&)>;

        /**
         * @brief Creates a WebSocket route.
         * @param path Path pattern; segments prefixed with ':' are parameters.
         * @param handler Callback invoked for a matching connection.
         */
        WebSocketRoute(const std::string& path, ConnectHandler handler);

        /**
         * @brief Matches a request target against this route's path pattern.
         * @param target Request target; any query string is ignored.
         * @param outParams Receives values for named path parameters on a match.
         * @return True if the target path matches; otherwise false.
         */
        bool match(const std::string& target, Params& outParams) const;

        /**
         * @brief Invokes the route's connection handler.
         * @param session Established WebSocket session.
         * @param params Path parameters extracted from the matching target.
         *
         * If this route has no connection handler, this method does nothing.
         */
        void on_connect(std::shared_ptr<WebSocketSession> session, const Params& params) const;

        /** @brief Returns the original path pattern used to create this route. */
        const std::string& path() const;

        /**
         * @brief Sets the route-specific text-message handler.
         * @param handler Callback invoked when the session receives a text message.
         */
        void set_message_handler(WebSocketSession::MessageHandler handler);
        /**
         * @brief Sets the route-specific binary-message handler.
         * @param handler Callback invoked when the session receives binary data.
         */
        void set_binary_handler(WebSocketSession::BinaryHandler handler);
        /**
         * @brief Sets the route-specific close handler.
         * @param handler Callback invoked when the session closes.
         */
        void set_close_handler(WebSocketSession::CloseHandler handler);
        /**
         * @brief Sets the route-specific error handler.
         * @param handler Callback invoked when a session error occurs.
         */
        void set_error_handler(WebSocketSession::ErrorHandler handler);

        /** @brief Returns the route-specific text-message handler, if set. */
        WebSocketSession::MessageHandler get_message_handler() const;
        /** @brief Returns the route-specific binary-message handler, if set. */
        WebSocketSession::BinaryHandler get_binary_handler() const;
        /** @brief Returns the route-specific close handler, if set. */
        WebSocketSession::CloseHandler get_close_handler() const;
        /** @brief Returns the route-specific error handler, if set. */
        WebSocketSession::ErrorHandler get_error_handler() const;

    private:
        std::regex convertPathToRegex(const std::string& path);
        std::vector<std::string> extractParamNames(const std::string& path);

        std::string originalPath_;
        std::regex pathRegex_;
        std::vector<std::string> paramNames_;
        ConnectHandler connect_handler_;

        WebSocketSession::MessageHandler message_handler_;
        WebSocketSession::BinaryHandler binary_handler_;
        WebSocketSession::CloseHandler close_handler_;
        WebSocketSession::ErrorHandler error_handler_;
    };

}