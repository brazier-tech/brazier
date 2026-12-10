/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../../include/brazier/net/TlsClient.hpp"

#include <memory>
#include <stdexcept>
#include <boost/asio/ssl/host_name_verification.hpp>

#include <openssl/x509v3.h>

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

    namespace {

        /**
         * @brief Configures certificate identity verification for a DNS name or IP.
         *
         * DNS hostnames are verified using Boost.Asio's RFC 6125 verifier.
         * IP literals are checked against the certificate's IP subjectAltName.
         */
        void configure_host_verification(ssl::context& context, const std::string& host) {
            boost::system::error_code ec;
            net::ip::make_address(host, ec);

            context.set_verify_mode(ssl::verify_peer);

            if (ec) {
                context.set_verify_callback(ssl::host_name_verification(host));
                return;
            }

            context.set_verify_callback([host](bool preverified, ssl::verify_context& verify_context) {
                if (!preverified)
                    return false;

                X509_STORE_CTX* native_context = verify_context.native_handle();

                if (X509_STORE_CTX_get_error_depth(native_context) != 0)
                    return true;

                X509* certificate = X509_STORE_CTX_get_current_cert(native_context);

                return certificate != nullptr
                    && X509_check_ip_asc(certificate, host.c_str(), 0) == 1;
            });
        }

    }

    TlsClient::TlsClient(net::any_io_executor ex, std::string host, std::uint16_t port, Timeouts timeouts) : ex_(net::make_strand(std::move(ex))), host_(std::move(host)), port_(port), timeouts_(std::move(timeouts)) {
        if (host_.empty())
            throw std::invalid_argument("TLS client hostname must not be empty");

        if (timeouts_.connect <= std::chrono::milliseconds::zero()
         || timeouts_.handshake <= std::chrono::milliseconds::zero()
         || timeouts_.write <= std::chrono::milliseconds::zero()
         || timeouts_.read <= std::chrono::milliseconds::zero()) {
            throw std::invalid_argument("TLS client timeouts must be positive");
        }

        ctx_.set_default_verify_paths();
        configure_host_verification(ctx_, host_);
    }

    void TlsClient::set_ca(const std::string& ca_file) {
        ctx_.load_verify_file(ca_file);
    }

    void TlsClient::set_client_cert(const std::string& cert_file, const std::string& key_file) {
        ctx_.use_certificate_chain_file(cert_file);
        ctx_.use_private_key_file(key_file, ssl::context::pem);
    }

    awaitable<void> TlsClient::connect() {
        co_await net::co_spawn(ex_, connect_impl(), net::use_awaitable);
    }

    awaitable<void> TlsClient::connect_impl() {
        close();

        auto stream = std::make_unique<ssl::stream<beast::tcp_stream>>(ex_, ctx_);

        // SNI for hostnames
        boost::system::error_code address_error;
        net::ip::make_address(host_, address_error);

        if (address_error && SSL_set_tlsext_host_name(stream->native_handle(), host_.c_str()) != 1)
            throw std::runtime_error("Failed to configure TLS SNI");

        using clock = std::chrono::steady_clock;

        const auto connect_deadline = clock::now() + timeouts_.connect;

        auto resolver = std::make_shared<tcp::resolver>(ex_);
        auto timed_out = std::make_shared<bool>(false);

        net::steady_timer resolver_timer(ex_);
        resolver_timer.expires_at(connect_deadline);

        resolver_timer.async_wait([resolver, timed_out](
            const boost::system::error_code& ec) {
            if (ec)
                return;

            *timed_out = true;
            resolver->cancel();
        });

        try {
            tcp::resolver::results_type endpoints;

            try {
                endpoints = co_await resolver->async_resolve(host_, std::to_string(port_), net::use_awaitable);
            }
            catch (const boost::system::system_error&) {
                resolver_timer.cancel();

                if (*timed_out || clock::now() >= connect_deadline)
                    throw beast::system_error(beast::make_error_code(beast::error::timeout));

                throw;
            }

            resolver_timer.cancel();

            if (*timed_out || clock::now() >= connect_deadline) {
                throw beast::system_error(
                    beast::make_error_code(beast::error::timeout));
            }

            auto& lowest_layer = beast::get_lowest_layer(*stream);

            lowest_layer.expires_at(connect_deadline);

            co_await lowest_layer.async_connect(endpoints, net::use_awaitable);

            lowest_layer.expires_never();

            lowest_layer.expires_after(timeouts_.handshake);

            co_await stream->async_handshake(ssl::stream_base::client, net::use_awaitable);

            lowest_layer.expires_never();

            // expose after successful connection
            stream_ = std::move(stream);
        }
        catch (...) {
            resolver_timer.cancel();
            throw;
        }
    }

    awaitable<void> TlsClient::send_raw(std::string data) {
        co_await net::co_spawn(ex_, send_raw_impl(std::move(data)), net::use_awaitable);
    }

    awaitable<void> TlsClient::send_raw_impl(std::string data) {
        if (!stream_ || !beast::get_lowest_layer(*stream_).socket().is_open())
            throw std::logic_error("TLS client is not connected");

        beast::get_lowest_layer(*stream_).expires_after(timeouts_.write);

        try {
            co_await net::async_write(*stream_, net::buffer(data), net::use_awaitable);
        }
        catch (...) {
            close();
            throw;
        }
    }

    awaitable<http::response<http::string_body>>
    TlsClient::read_response() {
        if (timeouts_.read <= std::chrono::milliseconds::zero())
            throw std::invalid_argument("Read timeout must be positive");

        co_return co_await net::co_spawn(
            ex_,
            read_response_impl(),
            net::use_awaitable);
    }

    awaitable<http::response<http::string_body>>
    TlsClient::read_response_impl() {
        using clock = std::chrono::steady_clock;

        if (!stream_ || !beast::get_lowest_layer(*stream_).socket().is_open())
            throw std::logic_error("TLS client is not connected");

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
            auto& socket = beast::get_lowest_layer(*stream_).socket();

            socket.cancel(ignored);
            socket.close(ignored);
        });

        http::response<http::string_body> response;

        try {
            co_await http::async_read( *stream_, buffer_, response, net::use_awaitable);

            if (state->timed_out || clock::now() >= deadline)
                throw_timeout();

            state->completed = true;
            timer.cancel();

            co_return response;
        }
        catch (...) {
            const bool timed_out = state->timed_out || clock::now() >= deadline;
            state->completed = true;

            timer.cancel();

            if (timed_out) {
                throw_timeout();
            }

            throw;
        }
    }

    void TlsClient::close() noexcept {
        if (stream_) {
            auto& lowest_layer = beast::get_lowest_layer(*stream_);

            lowest_layer.expires_never();

            boost::system::error_code ignored;
            lowest_layer.socket().close(ignored);

            stream_.reset();
        }

        buffer_.consume(buffer_.size());
    }

}