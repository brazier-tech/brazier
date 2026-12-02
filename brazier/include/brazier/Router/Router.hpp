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
#include <iostream>
#include <boost/beast/http.hpp>
#include <unordered_map>
#include <memory>
#include <functional>
#include <regex>
#include "Route.hpp"

namespace brazier {

    namespace beast = boost::beast;
    namespace http = beast::http;

    /**
     * @brief Describes an HTTP route independently of a Router instance.
     *
     * Create a definition with R(...) or CORS(...), then register it with a
     * Router instance using Router::add() or Router::operator<<().
     */
    struct RouteDefinition {
        /** @brief HTTP method handled by the route. */
        http::verb method;

        /** @brief Path pattern matched against the request target. */
        std::string path;

        /**
         * @brief Asynchronous handler called when the route matches.
         *
         * The handler receives the request, response to populate, and
         * parameters extracted from the path.
         */
        std::function<boost::asio::awaitable<void>(const Request&, Response&, const Params&)> handler;
    };

    /**
     * @brief Stores and dispatches HTTP routes for one server instance.
     *
     * Each Router owns its own route collection. Register route definitions
     * with this object; no route state is shared with other Router instances.
     */
    class Router {
        using Request = http::request<http::string_body>;
        using Response = http::response<http::string_body>;
        using Params = std::unordered_map<std::string, std::string>;

        std::unordered_map<http::verb, std::vector<Route>> routes_;

    public:
        /** @brief Asynchronous callback used to handle a matched HTTP route. */
        using Handler = std::function<boost::asio::awaitable<void>(const Request&, Response&, const Params&)>;

        /**
         * @brief Registers a route definition with this Router instance.
         * @param route Route method, path pattern, and handler to register.
         */
        void add(RouteDefinition route);

        /**
         * @brief Registers a route definition and returns this Router for chaining.
         * @param route Route method, path pattern, and handler to register.
         * @return A reference to this Router instance.
         *
         * This allows multiple definitions to be registered in one expression.
         */
        Router& operator<<(RouteDefinition route);

        /**
         * @brief Registers a route with this Router instance.
         * @param method HTTP method handled by the route.
         * @param path Path pattern matched against the request target.
         * @param handler Asynchronous callback invoked when the route matches.
         */
        void add(http::verb method, const std::string& path, Handler handler);

        /**
         * @brief Dispatches a request to the first matching route in this Router.
         * @param req Request to dispatch.
         * @param res Response to populate.
         * @return An awaitable that completes when request handling finishes.
         *
         * The request target's query string is ignored during path matching.
         * If no route matches the method and path, the response is set to
         * HTTP 404 Not Found.
         */
        boost::asio::awaitable<void> handle_request(const Request& req, Response& res);
    };
}