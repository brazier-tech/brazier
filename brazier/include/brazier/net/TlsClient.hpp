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
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

#include <boost/asio.hpp>
#include <boost/beast/core/tcp_stream.hpp>
#include <boost/beast/core/flat_buffer.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/ssl.hpp>

#include <openssl/ssl.h>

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
     * @brief Coroutine-based TLS client for raw writes and HTTP response reads.
     *
     * @details
     * The client verifies the server certificate chain and the identity of the
     * requested DNS hostname or IP address. It uses the default certificate
     * trust paths; set_ca() adds CA file.
     *
     * All asynchronous operations are executed through an internal strand.
     *
     * @warning Logical operations on one instance must not overlap.
     * @warning The client must remain alive while an operation is pending.
     * @note set_ca() and set_client_cert() must be called before connect().
     */
    class TlsClient {
    public:
        /**
         * @brief Creates a TLS client.
         *
         * @param[in] ex Executor used for asynchronous operations.
         * @param[in] host Target DNS hostname or IP address.
         * @param[in] port Target TCP port.
         * @param[in] timeouts Per-operation timeout configuration.
         *
         * @throws std::invalid_argument If the hostname or timeout configuration
         * is invalid.
         * @throws boost::system::system_error If the default trust paths cannot
         * be loaded.
         */
        TlsClient(net::any_io_executor ex, std::string host, std::uint16_t port,
            Timeouts timeouts = {});

        /**
         * @brief Loads an additional CA file for peer certificate verification.
         *
         * @param[in] ca_file Path to a PEM-encoded CA certificate or bundle.
         *
         * @throws boost::system::system_error If the file cannot be loaded.
         * @note Call before connect().
         */
        void set_ca(const std::string& ca_file);

        /**
         * @brief Loads a client certificate chain and its matching private key.
         *
         * @param[in] cert_file Path to the PEM certificate chain.
         * @param[in] key_file Path to the matching PEM private key.
         *
         * @throws boost::system::system_error If either file cannot be loaded.
         * @note Call before connect().
         */
        void set_client_cert(const std::string& cert_file, const std::string& key_file);

        /**
         * @brief Resolves the configured host, establishes TCP and performs TLS.
         *
         * @details The connect timeout covers DNS resolution and TCP connection.
         * The TLS handshake is then bounded separately by the handshake timeout.
         *
         * @throws boost::system::system_error If resolution, connection,
         * certificate verification or the handshake fails.
         */
        awaitable<void> connect();

        /**
         * @brief Writes raw bytes through the established TLS connection.
         *
         * @param[in] data Bytes to send. The string remains alive until the
         * asynchronous write completes.
         *
         * @throws std::logic_error If the client is not connected.
         * @throws boost::system::system_error If writing fails or times out.
         */
        awaitable<void> send_raw(std::string data);

        /**
         * @brief Reads one HTTP response using the configured read timeout.
         *
         * @return The parsed HTTP response.
         *
         * @throws std::logic_error If the client is not connected.
         * @throws boost::system::system_error If reading fails or times out.
         */
        awaitable<http::response<http::string_body>> read_response();

    private:
        /** @brief Executor that serializes all operations on this client. */
        net::strand<net::any_io_executor> ex_;

        /** @brief Target DNS hostname or IP address. */
        std::string host_;

        /** @brief Target TCP port. */
        std::uint16_t port_;

        /** @brief SSL context used by all streams owned by this client. */
        ssl::context ctx_{ ssl::context::tls_client };

        /** @brief Active TLS stream, assigned only after a successful handshake. */
        std::unique_ptr<ssl::stream<beast::tcp_stream>> stream_;

        /** @brief Buffer retaining unread bytes between HTTP reads. */
        beast::flat_buffer buffer_;

        /** @brief Per-operation timeout configuration. */
        Timeouts timeouts_;

        /** @brief Closes the active connection and discards buffered data. */
        void close() noexcept;

        /** @brief Implementation of connect(), executed on ex_. */
        awaitable<void> connect_impl();

        /** @brief Implementation of send_raw(), executed on ex_. */
        awaitable<void> send_raw_impl(std::string data);

        /** @brief Implementation of read_response(), executed on ex_. */
        awaitable<http::response<http::string_body>>
        read_response_impl();
    };

}