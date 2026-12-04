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
#include <string>
#include <regex>
#include <vector>
#include <unordered_map>
#include <sstream>
#include <functional>
#include <boost/asio/awaitable.hpp>
#include <boost/beast/http.hpp>

namespace beast = boost::beast;
namespace http = beast::http;

/** @brief HTTP request type handled by the HTTP router. */
using Request = http::request<http::string_body>;
/** @brief HTTP response type produced by HTTP route handlers. */
using Response = http::response<http::string_body>;
/** @brief Named path-parameter values extracted while matching a route. */
using Params = std::unordered_map<std::string, std::string>;

namespace brazier {

    /**
     * @brief Represents an HTTP route's path matcher and asynchronous handler.
     *
     * A Router stores Route objects after route definitions are registered.
     */
    class Route {
        std::regex pathRegex_;
        std::vector<std::string> paramNames_;
        std::string originalPath_;
        std::function<boost::asio::awaitable<void>(const Request&, Response&, const Params&)> handler_;

    public:
        /**
         * @brief Creates a route from a path pattern and handler.
         * @param path Path pattern; segments prefixed with ':' are parameters.
         * @param handler Asynchronous callback invoked for matching requests.
         */
        Route(const std::string& path,
            std::function<boost::asio::awaitable<void>(const Request&, Response&, const Params&)> handler);

        /**
         * @brief Matches a request target against this route's path pattern.
         * @param target Request target; any query string is ignored.
         * @param outParams Receives values for named path parameters on a match.
         * @return True if the target path matches; otherwise false.
         */
        bool match(const std::string& target, Params& outParams) const;

        /**
         * @brief Invokes this route's asynchronous handler.
         * @param req Request passed to the handler.
         * @param res Response passed to the handler for population.
         * @param params Path parameters extracted by match().
         * @return An awaitable that completes when the handler finishes.
         *
         * If this route has no handler, the operation completes without
         * invoking a callback.
         */
        boost::asio::awaitable<void> process(const Request& req, Response& res, const Params& params) const;

        /** @brief Returns the original path pattern used to create this route. */
        const std::string& path() const;

    private:
        static std::regex convertPathToRegex(const std::string& path);
        static std::vector<std::string> extractParamNames(const std::string& path);
    };
}