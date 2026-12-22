/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>
#include "../../../include/brazier/net/TcpClient.hpp"
#include "../../../include/brazier/Http"
#include "main.h"

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>

#include <optional>
#include <string>
#include <utility>

class TcpTestController : public brazier::Controller {
public:
    using Request = http::request<http::string_body>;
    using Response = http::response<http::string_body>;

	boost::asio::awaitable<void> show(const Request& req, Response& res, const Params& params) override {
		
		net::steady_timer timer(co_await net::this_coro::executor);
		
        timer.expires_after(std::chrono::seconds(2));

        co_await timer.async_wait(net::use_awaitable);

		co_return;
	}
};


class TcpClientTest : public ::testing::Test {
protected:
    boost::asio::io_context io_;

    const int kTestPort = port_global;
    const std::string kTestHost = host_global;

    brazier::TcpClient make_client(const std::string& host, uint16_t port, brazier::Timeouts timeouts = brazier::Timeouts()) {
        return brazier::TcpClient(io_.get_executor(), host, port, timeouts);
    }

    brazier::TcpClient make_client(brazier::Timeouts timeouts = brazier::Timeouts()) {
        return make_client(kTestHost, static_cast<uint16_t>(kTestPort), timeouts);
    }

    template<typename F>
    auto run(F&& coro_factory) {
        io_.restart();

        auto fut = boost::asio::co_spawn(io_, std::forward<F>(coro_factory), boost::asio::use_future);

        io_.run();
        
        return fut.get();
    }

	static void SetUpTestSuite() {
        brazier::Router router;
        auto test_controller = std::make_shared<TcpTestController>();

		if (g_test_http_server) {
			router << R(brazier::GET, "/test-timeout", test_controller, show);

			g_test_http_server->setRouter(std::move(router));
		}
	}
};

TEST_F(TcpClientTest, ConnectToInvalidHost) {
    EXPECT_THROW(run([this]() -> brazier::awaitable<void> {
        auto client = make_client("invalid_host", 12345);

        co_await client.connect();
    }), std::runtime_error);
}

TEST_F(TcpClientTest, ConnectToInvalidPort) {
    EXPECT_THROW(run([this]() -> brazier::awaitable<void> {
        auto client = make_client(kTestHost, 0);

        co_await client.connect();
    }), std::runtime_error);
}

TEST_F(TcpClientTest, ConnectToValidHostAndPort) {
    EXPECT_NO_THROW(run([this]() -> brazier::awaitable<void> {
        auto client = make_client();

        co_await client.connect();
     }));
}

TEST_F(TcpClientTest, SendRawData) {
    EXPECT_NO_THROW(run([this]() -> brazier::awaitable<void> {
        auto client = make_client();

        co_await client.connect();

        std::string request = "GET / HTTP/1.1\r\nHost: " + kTestHost + "\r\n\r\n";

        co_await client.send_raw(std::move(request));
    }));
}

TEST_F(TcpClientTest, ReadResponse) {
    auto response = run([this]() -> brazier::awaitable<brazier::http::response<brazier::http::string_body>> {
        brazier::Timeouts timeouts = brazier::Timeouts();
        timeouts.read = std::chrono::milliseconds(100);
        auto client = make_client();

        co_await client.connect();

        std::string request = "GET / HTTP/1.1\r\nHost: " + kTestHost + "\r\n\r\n";

        co_await client.send_raw(std::move(request));

        co_return co_await client.read_response();
    });

    EXPECT_EQ(response.result_int(), 404);
}

TEST_F(TcpClientTest, ReadResponseWithTimeout) {
    EXPECT_THROW(run([this]() -> brazier::awaitable<brazier::http::response<brazier::http::string_body>> {
            const std::chrono::milliseconds timeout = std::chrono::milliseconds(1);
            brazier::Timeouts timeouts = brazier::Timeouts(timeout, timeout, timeout, timeout);
            auto client = make_client(timeouts);

            co_await client.connect();

            std::string request = "GET /test-timeout HTTP/1.1\r\nHost: " + kTestHost + "\r\n\r\n";

            co_await client.send_raw(std::move(request));

            co_return co_await client.read_response();
        }
    ), std::exception);
}

TEST_F(TcpClientTest, SendWithoutConnectThrows) {
    EXPECT_THROW(
        run([this]() -> brazier::awaitable<void> {
            auto client = make_client();

            std::string request = "GET / HTTP/1.1\r\nHost: " + kTestHost + "\r\n\r\n";

            co_await client.send_raw(std::move(request));
        }
    ), std::exception);
}

TEST_F(TcpClientTest, ReadWithoutConnectThrows) {
    EXPECT_THROW(
        run([this]() -> brazier::awaitable<void> {
            auto client = make_client();

            auto response = co_await client.read_response();
        }
    ), std::exception);
}

TEST_F(TcpClientTest, ResponseContainsValidHttpData) {
    auto response =
        run([this]()->brazier::awaitable<brazier::http::response<brazier::http::string_body>> {

        auto client = make_client();

        co_await client.connect();

        std::string request = "GET / HTTP/1.1\r\nHost: " + kTestHost + "\r\n\r\n";

        co_await client.send_raw(std::move(request));

        co_return co_await client.read_response();
    });

    EXPECT_EQ(response.version(), 11);
    EXPECT_EQ(response.result_int(), 404);
    EXPECT_FALSE(response.reason().empty());
}