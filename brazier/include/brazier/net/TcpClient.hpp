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

namespace brazier {

    namespace beast = boost::beast;
    namespace http = beast::http;
    namespace net = boost::asio;
    namespace ssl = net::ssl;

    using tcp = net::ip::tcp;

    template<typename T>
    using awaitable = net::awaitable<T>;

    /**
     * @class TcpClient
     * @brief Coroutine-based asynchronous TCP client.
     *
     * @details
     * TcpClient performs non-blocking TCP communication on a supplied
     * executor and provides coroutine-friendly APIs for connecting,
     * sending raw requests and reading HTTP responses.
     *
     * Errors are reported via exceptions propagated through awaiting
     * coroutines.
     *
     * @warning Operations on a single instance must not overlap.
     *
     * @note The caller is responsible for keeping the executor running
     * and the client object alive for the duration of pending operations.
     */
    class TcpClient {
        /**
         * @brief Timeout applied to connect().
         *
         * @details Stored separately because it is configurable per instance
         * through the constructor.
         */
        std::chrono::microseconds timeout_;

    public:
        /**
         * @brief Constructs a client bound to @p host : @p port.
         *
         * @param[in] ex Executor on which all asynchronous operations run. Must
         * remain alive and driven for the lifetime of the client.
         * @param[in] host Target host name or IP address.
         * @param[in] port Target TCP port.
         * @param[in] timeout Connect timeout. Defaults to 5 seconds.
         *
         * @details
         * Creates the internal socket on @p ex. No connection is attempted
         * until connect() is awaited.
         */
        TcpClient(net::any_io_executor ex, std::string host, uint16_t port,
            std::chrono::microseconds timeout = std::chrono::seconds(5));

        /**
         * @brief Resolves the host and establishes a TCP connection.
         *
         * @throws boost::system::system_error If host resolution fails,
         * connection establishment fails, or the operation times out.
         *
         * @details
         * Asynchronously resolves @c host_ : @c port_ and connects to the
         * first endpoint. Both stages are bounded by @c timeout_.
         *
         * @note On success the coroutine completes normally. On failure an
         * exception is propagated to the awaiting coroutine.
         */
        awaitable<void> connect();

        /**
         **@brief Sends raw bytes over the es*ablished TCP connection.
         *
         * @pa*am[in] data Bytes to send. Passed *y value so the buffer
         * remains v*lid across suspension points.
         *
         * @throws std::runtime_error If the*socket is not connected.
         * @throw* boost::system::system_error If th* write operation fails.
         *
         * @det*ils
         * The coroutine completes onl* after the entire buffer has been
        ** successfully transmitted.
         */
        awaitable<void> send_raw(std::string data);

        /**
         * @brief Probes whether the TCP connection has been closed.
         *
         * @param[in] timeout Maximum time to wait for a single-byte read.
         * Defaults to 2 seconds.
         * @return @c true if the connection is closed (or was never
         * established); @c false if it appears open.
         *
         * @details
         * Issues a one-byte asynchronous read:
         * - data received: the byte is buffered and the call returns @c false;
         * - read timeout (@c operation_aborted from the internal timer): the
         *   connection is treated as open (@c false);
         * - EOF, reset, or any other error: the connection is treated as
         *   closed (@c true).
         *
         * The buffered byte is preserved for a subsequent read_response().
         */
        awaitable<bool> is_connection_closed(std::chrono::milliseconds timeout = std::chrono::seconds(2));

        /**
         * @brief Reads and parses a single HTTP response.
         *
         * @param[in] timeout Read timeout. Defaults to 10 seconds.
         *
         * @return Parsed HTTP response.
         *
         * @throws std::runtime_error If the socket is not connected.
         * @throws boost::system::system_error If reading fails, the connection
         * is closed, a timeout occurs, or the received message is malformed.
         *
         * @details
         * Uses the internal @c flat_buffer that persists across calls, so
         * bytes preserved by is_connection_closed() remain visible to the
         * HTTP parser.
         */
        awaitable<http::response<http::string_body>>
        read_response(std::chrono::milliseconds timeout = std::chrono::seconds(10));

    private:
        /**
         * @brief Executor on which all asynchronous operations run.
         */
        net::any_io_executor ex_;

        /**
         * @brief Target host name or IP address used by connect().
         */
        std::string host_;

        /**
         * @brief Target TCP port used by connect().
         */
        uint16_t port_;

        /**
         * @brief Underlying TCP socket.
         *
         * @details
         * The socket object is constructed together with the client, but the
         * actual TCP connection is established only after connect() completes
         * successfully.
         */
        tcp::socket socket_;

        /**
         * @brief Buffer that persists across asynchronous reads.
         *
         * @details Required for @c http::async_read, which may suspend with
         * partially received data, and used by is_connection_closed() to
         * preserve the probed byte.
         */
        beast::flat_buffer buffer_;
    };
}