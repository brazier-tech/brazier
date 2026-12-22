/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../../include/brazier/net/TcpClient.hpp"

using namespace brazier;

TcpClient::TcpClient(net::any_io_executor ex, std::string host, uint16_t port, Timeouts timeouts): timeouts_(timeouts), ex_(std::move(ex)), host_(std::move(host)), port_(port), socket_(ex_) {
    if (timeouts.connect < std::chrono::milliseconds::zero() || timeouts.handshake < std::chrono::milliseconds::zero() || timeouts.send < std::chrono::milliseconds::zero() || timeouts.read < std::chrono::milliseconds::zero())
        throw std::invalid_argument("TCP/TLS timeouts must be non-negative");
}

awaitable<void> TcpClient::connect() {
    tcp::resolver resolver(ex_);
    net::steady_timer timer(ex_);
    timer.expires_after(timeouts_.connect);

    timer.async_wait([&](const boost::system::error_code& e) {
        if (!e) {
            boost::system::error_code ignored;

            socket_.close(ignored);
            resolver.cancel();
        }
        });

    try {
        auto results = co_await resolver.async_resolve(host_, std::to_string(port_), net::use_awaitable);
        co_await net::async_connect(socket_, results, net::use_awaitable);
    }
    catch (...) {
        timer.cancel();
        throw;
    }

    timer.cancel();
}

awaitable<void> TcpClient::send_raw(std::string data) {
    if (!socket_.is_open())
        throw std::runtime_error("Socket is not connected");

    net::steady_timer timer(ex_);

    timer.expires_after(timeouts_.send);
    co_await net::async_write(socket_, net::buffer(data), net::use_awaitable);

    timer.cancel();

    co_return;
}

awaitable<http::response<http::string_body>>
TcpClient::read_response() {
    if (!socket_.is_open())
        throw std::runtime_error("Socket is not connected");

    net::steady_timer timer(ex_);

    timer.expires_after(timeouts_.read);
    timer.async_wait([this](const boost::system::error_code& e) {
        if (!e) {
            boost::system::error_code ignored;
            socket_.close(ignored);
        }
        });

    http::response<http::string_body> res;

    co_await http::async_read(socket_, buffer_, res, net::use_awaitable);

    timer.cancel();

    co_return res;
}