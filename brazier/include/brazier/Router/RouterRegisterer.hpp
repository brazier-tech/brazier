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
#include <memory>
#include "Router.hpp"
#include "WSRouter.hpp"
#include "types.hpp"

namespace brazier {

    /**
     * @brief Creates a route definition for a controller handler.
     * @param method HTTP method handled by the route.
     * @param path Route path pattern.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked when the route matches.
     * @return A RouteDefinition to register with Router::add() or Router::operator<<().
     * @def R(method, path, controller, handler)
     */
    #define R(method, path, controller, handler) \
            brazier::RouteDefinition{method, path, [controller](const Request& req, Response& res, const Params& params) -> boost::asio::awaitable<void> { \
                co_await controller->handler(req, res, params); \
            }}

    /**
     * @brief Creates an OPTIONS route definition that applies controller CORS handling.
     * @param path Route path pattern.
     * @param controller Shared controller pointer captured by the generated handler.
     * @return An OPTIONS RouteDefinition to register with Router::add() or Router::operator<<().
     * @def CORS(path, controller)
     */
    #define CORS(path, controller) \
            brazier::RouteDefinition{OPTIONS, path, [controller](const Request& req, Response& res, const Params& params) -> boost::asio::awaitable<void> { \
                controller->setCors(req, res); \
                co_return; \
            }}

    /**
     * @brief Registers a WebSocket route and its connection handler.
     * @param path Route path pattern.
     * @param controller Shared controller object that owns the handler.
     * @param handler Controller method invoked when a connection matches.
     * @def WS_R(path, controller, handler)
     */
    #define WS_R(path, controller, handler) \
        brazier::WebSocketRouter::instance().add_route(path, \
            [controller](std::shared_ptr<brazier::WebSocketSession> session, const brazier::Params& params) { \
                controller->handler(session, params); \
            })

    /**
     * @brief Sets the text-message handler on the WebSocket route matching path.
     * @param path Path used to locate a registered route.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked for text messages.
     *
     * If no route matches path, this macro does nothing.
     * @def WS_MSG(path, controller, handler)
     */
    #define WS_MSG(path, controller, handler) \
        { \
            brazier::Params dummy_params; \
            auto* route = brazier::WebSocketRouter::instance().find_route(path, dummy_params); \
            if (route) { \
                route->set_message_handler([controller](const std::string& msg, std::shared_ptr<brazier::WebSocketSession> session) { \
                    controller->handler(msg, session); \
                }); \
            } else { \
            } \
        } 

    /**
     * @brief Sets the binary-message handler on the WebSocket route matching path.
     * @param path Path used to locate a registered route.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked for binary messages.
     *
     * If no route matches path, this macro does nothing.
     * @def WS_BIN(path, controller, handler)
     */
    #define WS_BIN(path, controller, handler) \
        { \
            brazier::Params dummy_params; \
            auto* route = brazier::WebSocketRouter::instance().find_route(path, dummy_params); \
            if (route) { \
                route->set_binary_handler([controller](std::vector<uint8_t>&& data, std::shared_ptr<brazier::WebSocketSession> session) { \
                    controller->handler(std::move(data), session); \
                }); \
            } \
        }

    /**
     * @brief Sets the close handler on the WebSocket route matching path.
     * @param path Path used to locate a registered route.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked when the session closes.
     *
     * If no route matches path, this macro does nothing.
     * @def WS_CLOSE(path, controller, handler)
     */
    #define WS_CLOSE(path, controller, handler) \
        { \
            brazier::Params dummy_params; \
            auto* route = brazier::WebSocketRouter::instance().find_route(path, dummy_params); \
            if (route) { \
                route->set_close_handler([controller](std::shared_ptr<brazier::WebSocketSession> session) { \
                    controller->handler(session); \
                }); \
            } \
        }

    /**
     * @brief Sets the error handler on the WebSocket route matching path.
     * @param path Path used to locate a registered route.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked when a session error occurs.
     *
     * If no route matches path, this macro does nothing.
     * @def WS_ERR(path, controller, handler)
     */
    #define WS_ERR(path, controller, handler) \
        { \
            brazier::Params dummy_params; \
            auto* route = brazier::WebSocketRouter::instance().find_route(path, dummy_params); \
            if (route) { \
                route->set_error_handler([controller](const std::string& error, std::shared_ptr<brazier::WebSocketSession> session) { \
                    controller->handler(error, session); \
                }); \
            } \
        }

    /**
     * @brief Sets the process-wide fallback text-message handler.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked when a route has no text handler,
     *     or when no route matches.
     * @def WS_G_MSG(controller, handler)
     */
    #define WS_G_MSG(controller, handler) \
        brazier::WebSocketRouter::instance().set_global_message_handler( \
            [controller](const std::string& msg, std::shared_ptr<brazier::WebSocketSession> session) { \
                controller->handler(msg, session); \
            })

    /**
     * @brief Sets the process-wide fallback binary-message handler.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked when a route has no binary handler,
     *     or when no route matches.
     * @def WS_G_BIN(controller, handler)
     */
    #define WS_G_BIN(controller, handler) \
        brazier::WebSocketRouter::instance().set_global_binary_handler( \
            [controller](std::vector<uint8_t>&& data, std::shared_ptr<brazier::WebSocketSession> session) { \
                controller->handler(std::move(data), session); \
            })

    /**
     * @brief Sets the process-wide close handler.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked when a session closes.
     * @def WS_G_CLOSE(controller, handler)
     */
    #define WS_G_CLOSE(controller, handler) \
        brazier::WebSocketRouter::instance().set_global_close_handler( \
            [controller](std::shared_ptr<brazier::WebSocketSession> session) { \
                controller->handler(session); \
            })

    /**
     * @brief Sets the process-wide fallback error handler.
     * @param controller Shared controller pointer captured by the generated handler.
     * @param handler Controller method invoked when a route has no error handler,
     *     or when no route matches.
     * @def WS_G_ERR(controller, handler)
     */
    #define WS_G_ERR(controller, handler) \
        brazier::WebSocketRouter::instance().set_global_error_handler( \
            [controller](const std::string& error, std::shared_ptr<brazier::WebSocketSession> session) { \
                controller->handler(error, session); \
            })
}