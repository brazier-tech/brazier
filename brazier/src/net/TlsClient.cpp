/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../../include/brazier/net/TlsClient.hpp"
#include <boost/asio/ssl/host_name_verification.hpp>

using namespace brazier;

TlsClient::TlsClient(net::any_io_executor ex, std::string host, unsigned short port, Timeouts timeouts) : ex_(std::move(ex)), host_(std::move(host)), port_(port), timeouts_(timeouts) {
    ctx_.set_default_verify_paths();
    ctx_.set_verify_mode(ssl::verify_peer);
    ctx_.set_verify_callback(ssl::host_name_verification(host_));

    if (timeouts.connect < std::chrono::milliseconds::zero() || timeouts.handshake < std::chrono::milliseconds::zero() || timeouts.send < std::chrono::milliseconds::zero() || timeouts.read < std::chrono::milliseconds::zero())
        throw std::invalid_argument("TCP/TLS timeouts must be non-negative");
}

void TlsClient::set_ca(const std::string& ca_file) {
    ctx_.load_verify_file(ca_file);
    ctx_.set_verify_mode(ssl::verify_peer);
    ctx_.set_verify_callback(ssl::host_name_verification(host_));
}

void TlsClient::set_client_cert(const std::string& cert_file, const std::string& key_file) {
    ctx_.use_certificate_chain_file(cert_file);
    ctx_.use_private_key_file(key_file, ssl::context::pem);
}

awaitable<void> TlsClient::connect()
{
    auto stream = std::make_unique<ssl::stream<beast::tcp_stream>>(ex_, ctx_);

    boost::system::error_code ec;
    net::ip::make_address(host_, ec);

    if (ec) {
        if (!SSL_set_tlsext_host_name(stream->native_handle(), host_.c_str()))
            throw std::runtime_error("Failed to set TLS host name");
    }

    tcp::resolver resolver(ex_);

    auto results = co_await resolver.async_resolve(host_, std::to_string(port_), net::use_awaitable);

    beast::get_lowest_layer(*stream).expires_after(timeouts_.connect);
    co_await beast::get_lowest_layer(*stream).async_connect(results, net::use_awaitable);

    co_await stream->async_handshake(ssl::stream_base::client, net::use_awaitable);

	stream_ = std::move(stream);
}

awaitable<void> TlsClient::send_raw(std::string data) {
    if (!stream_)
        throw std::runtime_error("TLS stream is not initialized");

    beast::get_lowest_layer(*stream_).expires_after(timeouts_.send);

    co_await net::async_write(*stream_, net::buffer(data), net::use_awaitable);

    co_return;
}

awaitable<http::response<http::string_body>>
TlsClient::read_response() {
    if (!stream_)
        throw std::runtime_error("Socket is not connected");

    beast::get_lowest_layer(*stream_).expires_after(timeouts_.read);

    http::response<http::string_body> res;

    co_await http::async_read(*stream_, buffer_, res, net::use_awaitable);

    co_return res;
}