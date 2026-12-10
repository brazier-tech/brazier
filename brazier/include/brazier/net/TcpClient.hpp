/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <utility>

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http.hpp>

#include "./Timeouts.hpp"

namespace brazier {

    namespace beast = boost::beast;
    namespace http = beast::http;
    namespace net = boost::asio;
    namespace ssl = net::ssl;

    using tcp = net::ip::tcp;

    template<typename T>
    using awaitable = net::awaitable<T>;

    /**
     * @brief Coroutine-based TCP client for raw writes and HTTP response reads.
     * @warning Operations on one instance must not overlap.
     * @note Keep the executor running and the client alive while operations are pending.
     */
    class TcpClient {
        /** @brief Timeout for resolution and connection in connect(). */
        std::chrono::microseconds timeout_;

    public:
        /**
         * @brief Creates a client for @p host and @p port.
         * @param[in] ex Executor for asynchronous operations; it must remain running.
         * @param[in] host Target host name or IP address.
         * @param[in] port Target TCP port.
         * @param[in] timeouts Client timeouts struct; all default to 5 seconds.
         */
        TcpClient(net::any_io_executor ex, std::string host, uint16_t port, Timeouts timeouts = {});

        /**
         * @brief Resolves the configured host and port, then establishes a TCP connection.
         * @details Resolution and connection are bounded by @c timeout_.
         * @throws boost::system::system_error If resolution or connection fails,
         * or the operation is cancelled when the timeout expires.
         */
        awaitable<void> connect();

        /**
         * @brief Writes raw bytes to the socket.
         * @param[in] data Bytes to send; owned by the coroutine across suspension.
         * @throws std::runtime_error If the socket is not open.
         * @throws boost::system::system_error If the write fails.
         */
        awaitable<void> send_raw(std::string data);

        /**
         * @brief Reads and parses one HTTP response.
         * @return The parsed HTTP response.
         * @throws std::runtime_error If the socket is not open.
         * @throws boost::system::system_error If the read fails or times out.
         */
        awaitable<http::response<http::string_body>>
        read_response();

    private:
        /** @brief Executor for asynchronous operations. */
        net::any_io_executor ex_;

        /** @brief Host name or IP address to resolve. */
        std::string host_;

        /** @brief TCP port to resolve. */
        uint16_t port_;

        /** @brief Underlying TCP socket. */
        tcp::socket socket_;

        /** @brief Buffer retaining unread bytes between HTTP reads. */
        beast::flat_buffer buffer_;

        /** @brief Client timeouts. */
        Timeouts timeouts_;

        /** @brief Closes the socket and discards buffered data. */
        void close() noexcept;

        /** @brief Implementation of connect(), executed on ex_. */
        awaitable<void> connect_impl();

        awaitable<void> send_raw_impl(std::string data);

        awaitable<http::response<http::string_body>>
        read_response_impl();
    };
}