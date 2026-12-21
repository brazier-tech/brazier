/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../include/brazier/HttpsServer.hpp"



net::awaitable<void> brazier::HttpsServer::serve_client(tcp::socket socket)
{
    auto ctx = get_ssl_ctx();
    ssl::stream<tcp::socket> stream(std::move(socket), *ctx);

    {
        net::steady_timer hs_timer(co_await net::this_coro::executor);

        hs_timer.expires_after(tls_.handshake_timeout);

        hs_timer.async_wait([&](beast::error_code ec) {
            if (!ec) {
                beast::error_code ignore;
                stream.next_layer().close(ignore);
            }
            });

        beast::error_code hs_ec;
        co_await stream.async_handshake(ssl::stream_base::server, net::redirect_error(net::use_awaitable, hs_ec));

        hs_timer.cancel();

        if (hs_ec) {
            Logger::log("TLS handshake failed: " + hs_ec.message(), "WARNING");

            co_return;
        }
    }

    co_await process_requests(stream);

    {
        net::steady_timer sd_timer(co_await net::this_coro::executor);

        sd_timer.expires_after(std::chrono::seconds(2));

        sd_timer.async_wait([&](beast::error_code ec) {
            if (!ec) {
                beast::error_code ignore;
                stream.next_layer().close(ignore);
            }
            });

        beast::error_code sd_ec;
        co_await stream.async_shutdown(net::redirect_error(net::use_awaitable, sd_ec));

        sd_timer.cancel();
    }

    {
        beast::error_code ec;
        stream.next_layer().shutdown(tcp::socket::shutdown_both, ec);
        stream.next_layer().close(ec);
    }
}