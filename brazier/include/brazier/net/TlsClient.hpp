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
#include <utility>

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
     * @brief Coroutine-based TLS client for raw writes and HTTP response reads.
     * @details Peer certificates are verified using the default trust paths;
     * set_ca() loads an additional CA file.
     * @warning Operations on one instance must not overlap.
     * @note Keep the executor running and the client alive while operations are pending.
     */
    class TlsClient {
    public:
        /**
         * @brief Creates a client for @p host and @p port.
         * @param[in] ex Executor for asynchronous operations; it must remain running.
         * @param[in] host Target host name or IP address.
         * @param[in] port Target TCP port.
         * @details Uses the default CA paths, verifies the peer certificate and
         * checks the certificate host name.
         * @throws boost::system::system_error If the default CA paths cannot be loaded.
         */
        TlsClient(net::any_io_executor ex, std::string host, unsigned short port);

        /**
         * @brief Loads an additional CA file for peer verification.
         * @param[in] ca_file Path to a PEM CA bundle.
         * @throws boost::system::system_error If the file cannot be loaded.
         * @note Synchronous; call before connect().
         */
        void set_ca(const std::string& ca_file);

        /**
         * @brief Loads the client certificate chain and matching private key.
         * @param[in] cert_file Path to the PEM certificate chain.
         * @param[in] key_file Path to the matching PEM private key.
         * @throws boost::system::system_error If either file cannot be loaded.
         * @note Synchronous; call before connect().
         */
        void set_client_cert(const std::string& cert_file, const std::string& key_file);

        /**
         * @brief Resolves the host, connects to an endpoint and performs a TLS handshake.
         * @throws std::runtime_error If setting the TLS server name fails.
         * @throws boost::system::system_error If resolution, connection, certificate
         * verification or the handshake fails.
         */
        awaitable<void> connect();

        /**
         * @brief Writes raw data through the TLS connection.
         * @param[in] data Bytes to send; owned by the coroutine across suspension.
         * @throws std::runtime_error If no TLS stream is initialized.
         * @throws boost::system::system_error If the write fails.
         */
        awaitable<void> send_raw(std::string data);

        /**
         * @brief Reads and parses one HTTP response.
         * @param[in] timeout Read timeout; defaults to 5 seconds.
         * @return The parsed HTTP response.
         * @throws std::runtime_error If no TLS stream is initialized.
         * @throws boost::system::system_error If the read fails or times out.
         */
        awaitable<http::response<http::string_body>>
        read_response(std::chrono::milliseconds timeout = std::chrono::seconds(5));

    private:
        /** @brief Executor for asynchronous operations. */
        net::any_io_executor ex_;

        /** @brief Host name or IP address used for resolution and verification. */
        std::string host_;

        /** @brief Target TCP port. */
        unsigned short port_;

        /** @brief SSL context used by TLS streams. */
        ssl::context ctx_{ ssl::context::tls_client };

        /** @brief Active TLS stream, set after a successful handshake. */
        std::unique_ptr<ssl::stream<beast::tcp_stream>> stream_;

        /** @brief Buffer retaining unread bytes between HTTP reads. */
        beast::flat_buffer buffer_;

        /** @brief Timeout applied to raw writes. */
        std::chrono::milliseconds kSocketTimeoutSec{ std::chrono::seconds(5) };
    };

}