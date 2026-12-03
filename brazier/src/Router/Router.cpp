/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../../include/brazier/Router/Router.hpp"

using namespace brazier;

void Router::add(RouteDefinition route) {
    add(route.method, route.path, std::move(route.handler));
}

Router& Router::operator<<(RouteDefinition route) {
    add(std::move(route));
    return *this;
}

void Router::add(http::verb method, const std::string& path, Handler handler) {
    routes_[method].emplace_back(path, std::move(handler));
}

boost::asio::awaitable<void> Router::handle_request(const Request& req, Response& res) {
    auto method = req.method();
    std::string target = std::string(req.target());

    if (routes_.find(method) != routes_.end()) {
        for (const auto& route : routes_[method]) {
            Params params;
            if (route.match(target, params)) {
                co_await route.process(req, res, params);
                co_return;
            }
        }
    }

    res.result(http::status::not_found);
    res.body() = "404 Not Found";
    res.prepare_payload();
    co_return;
}