/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../../include/brazier/net/TcpClient.hpp"

#include <memory>
#include <stdexcept>

namespace brazier {

    namespace {

        /**
         * @brief Throws the error used to report an expired Beast I/O deadline.
         */
        [[noreturn]] void throw_timeout() {
            throw boost::system::system_error(
                beast::make_error_code(beast::error::timeout));
        }

    }

    TcpClient::TcpClient(net::any_io_executor ex, std::string host,
        std::uint16_t port, Timeouts timeouts)
        : ex_(net::make_strand(std::move(ex))),
          host_(std::move(host)),
          port_(port),
          socket_(ex_),
          timeouts_(std::move(timeouts)) {
        if (host_.empty())
            throw std::invalid_argument("TCP client hostname must not be empty");

        if (timeouts_.connect <= std::chrono::milliseconds::zero()
            || timeouts_.write <= std::chrono::milliseconds::zero()
            || timeouts_.read <= std::chrono::milliseconds::zero()) {
            throw std::invalid_argument("TCP client timeouts must be positive");
        }
    }

    awaitable<void> TcpClient::connect() {
        co_await net::co_spawn(ex_, connect_impl(), net::use_awaitable);
    }

    awaitable<void> TcpClient::connect_impl() {
        using clock = std::chrono::steady_clock;

        close();

        const auto deadline = clock::now() + timeouts_.connect;

        auto resolver = std::make_shared<tcp::resolver>(ex_);
        auto timed_out = std::make_shared<bool>(false);

        net::steady_timer timer(ex_);
        timer.expires_at(deadline);

        timer.async_wait([this, resolver, timed_out](
            const boost::system::error_code& ec) {
            if (ec)
                return;

            *timed_out = true;
            resolver->cancel();
            close();
        });

        try {
            const auto endpoints = co_await resolver->async_resolve(
                host_,
                std::to_string(port_),
                net::use_awaitable);

            if (*timed_out || clock::now() >= deadline)
                throw_timeout();

            co_await net::async_connect(socket_, endpoints, net::use_awaitable);

            if (*timed_out || clock::now() >= deadline)
                throw_timeout();

            timer.cancel();
        }
        catch (...) {
            timer.cancel();
            close();

            if (*timed_out || clock::now() >= deadline)
                throw_timeout();

            throw;
        }
    }

    awaitable<void> TcpClient::send_raw(std::string data) {
        co_await net::co_spawn(
            ex_,
            send_raw_impl(std::move(data)),
            net::use_awaitable);
    }

    awaitable<void> TcpClient::send_raw_impl(std::string data) {
        using clock = std::chrono::steady_clock;

        if (!socket_.is_open())
            throw std::logic_error("TCP client is not connected");

        const auto deadline = clock::now() + timeouts_.write;
        auto timed_out = std::make_shared<bool>(false);

        net::steady_timer timer(ex_);
        timer.expires_at(deadline);

        timer.async_wait([this, timed_out](
            const boost::system::error_code& ec) {
            if (ec)
                return;

            *timed_out = true;
            close();
        });

        try {
            co_await net::async_write(
                socket_,
                net::buffer(data),
                net::use_awaitable);

            if (*timed_out || clock::now() >= deadline)
                throw_timeout();

            timer.cancel();
        }
        catch (...) {
            timer.cancel();
            close();

            if (*timed_out || clock::now() >= deadline)
                throw_timeout();

            throw;
        }
    }

    awaitable<http::response<http::string_body>>
    TcpClient::read_response() {
        if (timeouts_.read <= std::chrono::milliseconds::zero())
            throw std::invalid_argument("Read timeout must be positive");

        co_return co_await net::co_spawn(ex_,read_response_impl(), net::use_awaitable);
    }

    awaitable<http::response<http::string_body>>
    TcpClient::read_response_impl() {
        using clock = std::chrono::steady_clock;

        if (!socket_.is_open())
            throw std::logic_error("TCP socket is not connected");

        const auto deadline = clock::now() + timeouts_.read;

        struct TimerState {
            bool completed = false;
            bool timed_out = false;
        };

        auto state = std::make_shared<TimerState>();

        net::steady_timer timer(ex_);
        timer.expires_at(deadline);

        timer.async_wait([this, state](const boost::system::error_code& ec) {
            if (ec || state->completed)
                return;

            state->timed_out = true;

            boost::system::error_code ignored;
            socket_.cancel(ignored);
            socket_.close(ignored);
        });

        http::response<http::string_body> response;

        try {
            co_await http::async_read( socket_, buffer_, response, net::use_awaitable);

            if (state->timed_out || clock::now() >= deadline)
                throw_timeout();

            state->completed = true;
            timer.cancel();
        }
        catch (...) {
            const bool timed_out = state->timed_out || clock::now() >= deadline;

            state->completed = true;
            timer.cancel();

            close();

            if (timed_out)
                throw_timeout();

            throw;
        }

        co_return response;
    }

    void TcpClient::close() noexcept {
        boost::system::error_code ignored;

        socket_.close(ignored);
        buffer_.consume(buffer_.size());
    }

}