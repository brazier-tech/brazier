/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <chrono>
#include <memory>
#include <optional>
#include <string>

#include <boost/asio.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/beast.hpp>
#include <boost/beast/ssl.hpp>

#include <openssl/ssl.h>

namespace brazier {

    namespace beast = boost::beast;
    namespace http = beast::http;
    namespace net = boost::asio;
    namespace ssl = net::ssl;

    using tcp = net::ip::tcp;

    template<typename T>
    using awaitable = net::awaitable<T>;

    /**
     * @class TlsClient
     * @brief Coroutine-based asynchronous TLS client.
     *
     * @details
     * TlsClient provides non-blocking TLS communication on a supplied
     * executor and exposes coroutine-friendly APIs for establishing
     * TLS connections, sending requests and reading HTTP responses.
     *
     * Server certificate verification is disabled by default and can be
     * enabled with set_ca().
     *
     * Errors are reported via exceptions propagated through awaiting
     * coroutines.
     *
     * @warning Operations on a single instance must not overlap.
     *
     * @note The caller is responsible for keeping both the executor and
     * the client object alive while asynchronous operations are pending.
     */
    class TlsClient {
    public:
        /**
         * @brief Constructs a client bound to @p host : @p port.
         *
         * @param[in] ex Executor on which all asynchronous operations run. Must
         * remain alive and driven for the lifetime of the client.
         * @param[in] host Target host name or IP address.
         * @param[in] port Target TCP port.
         *
         * @details
         * Initializes the SSL context as a TLS client and sets
         * @c ssl::verify_none. No connection is attempted until connect() is
         * awaited.
         */
        TlsClient(net::any_io_executor ex, std::string host, unsigned short port);

        /**
         * @brief Enables server certificate verification using @p ca_file.
         *
         * @param[in] ca_file Path to a PEM CA bundle.
         *
         * @details
         * Loads @p ca_file into the SSL context, switches verification to
         * @c ssl::verify_peer, and installs host-name verification against the
         * host passed to the constructor.
         *
         * @throws boost::system::system_error If @p ca_file cannot be loaded.
         *
         * @note Synchronous; must be called before connect().
         */
        void set_ca(const std::string& ca_file);

        /**
         * @brief Configures a client certificate and private key.
         *
         * @param[in] cert_file Path to a PEM client certificate chain.
         * @param[in] key_file Path to the matching PEM private key.
         *
         * @throws boost::system::system_error If either file cannot be loaded.
         *
         * @note Synchronous; must be called before connect().
         */
        void set_client_cert(const std::string& cert_file, const std::string& key_file);

        /**
         * @brief Resolves the host, establishes a TCP connection and performs
         * a TLS handshake.
         *
         * @details
         * Creates a new TLS stream, resolves the configured host, connects
         * to the target endpoint and completes the client-side TLS handshake.
         *
         * @throws boost::system::system_error On resolution, connection,
         * certificate validation or handshake failure.
         */
        awaitable<void> connect();

        /**
         * @brief Sends raw data through the established TLS connection.
         *
         * @param[in] data Data to transmit.
         *
         * @throws std::runtime_error If no TLS connection exists.
         * @throws boost::system::system_error If the write operation fails.
         */
        awaitable<void> send_raw(std::string data);

        /**
         * @brief Probes whether the TLS connection has been closed.
         *
         * @param[in] timeout Maximum time to wait for a single-byte read. Defaults to 2 seconds.
         * 
         * @return @c true if the connection is closed (or was never established); @c false if it appears open.
         *
         * @details
         * Issues a one-byte asynchronous read:
         * - data received: the byte is buffered and the call returns @c false;
         * - timeout: the connection is treated as open (@c false);
         * - EOF, reset, or any other error: the connection is treated as
         *   closed (@c true).
         *
         * The buffered byte is preserved for a subsequent read_response().
         *
         * @note The timeout bounds each individual read, not the total probe;
         * the SSL layer may still need to perform handshake-related work.
         */
        awaitable<bool> is_connection_closed(std::chrono::milliseconds timeout = std::chrono::seconds(2));

        /**
         * @brief Reads and parses a single HTTP response.
         *
         * @param[in] timeout Read timeout.
         *
         * @return Parsed HTTP response.
         *
         * @details
         * Uses the internal buffer which persists between operations, allowing
         * bytes preserved by is_connection_closed() to be consumed later by the
         * HTTP parser.
         *
         * @throws std::runtime_error If no TLS connection exists.
         * @throws boost::system::system_error On timeout, EOF, parse failure
         * or any transport-layer error.
         */
        awaitable<http::response<http::string_body>>
        read_response(std::chrono::milliseconds timeout = std::chrono::seconds(5));

    private:
        /**
         * @brief Executor on which all asynchronous operations run.
         */
        net::any_io_executor ex_;

        /**
         * @brief Target host name or IP address used by connect() and host-name
         * verification in set_ca().
         */
        std::string host_;

        /**
         * @brief Target TCP port used by connect().
         */
        unsigned short port_;

        /**
         * @brief SSL context shared by every stream created by this instance.
         */
        ssl::context ctx_{ ssl::context::tls_client };

        /**
         * @brief Active TLS stream. Null until connect() is awaited.
         */
        std::unique_ptr<ssl::stream<beast::tcp_stream>> stream_;

        /**
         * @brief Buffer that persists across asynchronous reads.
         *
         * @details Required for @c http::async_read, which may suspend with
         * partially received data, and used by is_connection_closed() to
         * preserve the probed byte.
         */
        beast::flat_buffer buffer_;

        /**
         * @brief Timeout applied to connect, TLS handshake, and send_raw().
         */
        std::chrono::milliseconds kSocketTimeoutSec{ std::chrono::seconds(5) };
    };

}