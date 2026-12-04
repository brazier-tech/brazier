/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>
#include "../../../include/brazier/net/TlsClient.hpp"
#include "main.h"

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>

#include <optional>
#include <string>
#include <utility>

std::string ca_cert() {
    return brazier::ConfigManager::getGlobal().get("https_server.tls.ca_file", std::string("certs/ca.crt"));
}

class TlsClientTest : public ::testing::Test {
protected:
    boost::asio::io_context io_;

    brazier::TlsClient make_client(const std::string& host, int port) {
        return brazier::TlsClient(io_.get_executor(), host, port);
    }

    brazier::TlsClient make_client() {
        return make_client(https_host_global, https_port_global);
    }

    template<typename T, typename F>
    T run(F&& coro) {
        io_.restart();

        auto fut = boost::asio::co_spawn(io_, std::forward<F>(coro), boost::asio::use_future);

        io_.run();

        return fut.get();
    }
};

TEST_F(TlsClientTest, ConnectToInvalidHost) {
    EXPECT_THROW(
        run<void>([this]() -> boost::asio::awaitable<void> {
            auto client = make_client("invalid_host", 12345);

            co_await client.connect();
            }),
        std::exception
    );
}

TEST_F(TlsClientTest, ConnectToInvalidPort) {
    EXPECT_THROW(
        run<void>([this]() -> boost::asio::awaitable<void> {
            auto client = make_client(https_host_global, 0);

            co_await client.connect();
            }),
        std::exception
    );
}

TEST_F(TlsClientTest, ConnectToValidHostAndPort) {
    EXPECT_NO_THROW(
        run<void>([this]() -> boost::asio::awaitable<void> {
            auto client = make_client();
			client.set_ca(ca_cert());

            co_await client.connect();
            })
    );
}

TEST_F(TlsClientTest, ConnectWithCaVerifiesServer) {
    EXPECT_NO_THROW(
        run<void>([this]() -> boost::asio::awaitable<void> {
            auto client = make_client();
            client.set_ca(ca_cert());

            co_await client.connect();
            })
    );
}

TEST_F(TlsClientTest, ConnectWithInvalidCaFails) {
    auto client = make_client();
    client.set_ca("app/certs/invalid_ca.crt");

    EXPECT_THROW(
        run<void>([&client]() -> boost::asio::awaitable<void> {
            co_await client.connect();
            }),
        std::exception
    );
}

TEST_F(TlsClientTest, SendRawData) {
    EXPECT_NO_THROW(
        run<void>([this]() -> boost::asio::awaitable<void> {
            auto client = make_client();
            client.set_ca(ca_cert());

            co_await client.connect();

            std::string request = "GET / HTTP/1.1\r\nHost: " + https_host_global + "\r\nConnection: close\r\n\r\n";

            co_await client.send_raw(std::move(request));
            })
    );
}

TEST_F(TlsClientTest, ReadResponse) {
    auto response = run<brazier::http::response<brazier::http::string_body>>(
        [this]() -> boost::asio::awaitable<brazier::http::response<brazier::http::string_body>> {
            auto client = make_client();
            client.set_ca(ca_cert());

            co_await client.connect();

            std::string request = "GET / HTTP/1.1\r\nHost: " + std::string(https_host_global) + "\r\nConnection: close\r\n\r\n";

            co_await client.send_raw(std::move(request));

            co_return co_await client.read_response();
        });

    EXPECT_EQ(response.result_int(), 404);
}

TEST_F(TlsClientTest, SendWithoutConnectThrows) {
    auto client = make_client();

    EXPECT_THROW(
        run<void>([&client]() -> boost::asio::awaitable<void> {
            std::string request =
                "GET / HTTP/1.1\r\n"
                "Host: localhost\r\n"
                "Connection: close\r\n\r\n";

            co_await client.send_raw(std::move(request));
            }),
        std::exception
    );
}

TEST_F(TlsClientTest, ReadWithoutConnectThrows) {
    auto client = make_client();

    EXPECT_THROW(
        run<void>([&client]() -> boost::asio::awaitable<void> {
            co_await client.read_response();
            }),
        std::exception
    );
}

TEST_F(TlsClientTest, MultipleConnectCallsSucceed) {
    EXPECT_NO_THROW(
        run<void>([this]() -> boost::asio::awaitable<void> {
            auto client = make_client();
            client.set_ca(ca_cert());

            co_await client.connect();
            co_await client.connect();
            })
    );
}

TEST_F(TlsClientTest, InvalidCaPathThrowsImmediately) {
    auto client = make_client();

    EXPECT_THROW(
        client.set_ca("not_existing.crt"),
        std::exception
    );
}

TEST_F(TlsClientTest, InvalidHttpRequest) {
    EXPECT_THROW(
        run<void>([this]() -> boost::asio::awaitable<void> {
            auto client = make_client();
            client.set_ca(ca_cert());

            co_await client.connect();

            co_await client.send_raw("broken");

            auto response = co_await client.read_response();
        }),
        std::exception
    );
}

TEST_F(TlsClientTest, ConnectWithWrongHostnameFails) {
    EXPECT_THROW(
        run<void>([this]() -> boost::asio::awaitable<void> {
            auto client = make_client("127.0.0.2", https_port_global);

            client.set_ca(ca_cert());

            co_await client.connect();
        }),
        std::exception
    );
}