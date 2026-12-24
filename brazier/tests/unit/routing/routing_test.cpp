/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <thread>
#include <chrono>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/write.hpp>
#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/asio/use_future.hpp>

#include "../../../include/brazier/Core"
#include "../../../include/brazier/Http"
#include "../../../include/brazier/net/TcpClient.hpp"
#include "main.h"

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;

using namespace brazier;

namespace {

bool IsPeerClosed(const boost::system::error_code& error) {
    return error == net::error::eof || error == net::error::connection_reset || error == net::error::connection_aborted || error == http::error::end_of_stream;
}

}

class TestController : public brazier::Controller {
public:
    using Request = http::request<http::string_body>;
    using Response = http::response<http::string_body>;

    boost::asio::awaitable<void> show(const Request& req, Response& res, const Params& params) override {
        res.result(http::status::ok);
        res.set(http::field::content_type, "text/plain");
        res.body() = "TestController show method called";

        co_return;
    }

    boost::asio::awaitable<void> json_response(const Request& req, Response& res, const Params& params) {
        res.result(http::status::ok);
        res.set(http::field::content_type, "application/json");
        res.body() = R"({"status":"success","message":"JSON response from TestController"})";

        co_return;
    }

    boost::asio::awaitable<void> echo_post(const Request& req, Response& res, const Params& params) {
        res.result(http::status::ok);
        res.set(http::field::content_type, "application/json");
        res.body() = req.body();

        co_return;
    }

    boost::asio::awaitable<void> worker_recovery(const Request& req, Response& res, const Params& params) {
        auto executor = co_await net::this_coro::executor;

        net::post(executor, [] { throw 42; });

        co_await net::post(executor, net::use_awaitable);

        res.result(http::status::ok);
        res.body() = "worker resumed";

        co_return;
    }
};

class RouterIsolationController : public brazier::Controller {
public:
    boost::asio::awaitable<void> route_a(const Request&, Response& res, const Params&) {
        res.result(http::status::ok);
        res.body() = "route A";

        co_return;
    }

    boost::asio::awaitable<void> route_b(const Request&, Response& res, const Params&) {
        res.result(http::status::ok);
        res.body() = "route B";

        co_return;
    }

    boost::asio::awaitable<void> isolated(const Request&, Response& res, const Params&) {
        res.result(http::status::ok);
        res.body() = "isolated route";

        co_return;
    }
};

brazier::Router BuildHttpRoutingTestRouter() {
    brazier::Router router;
    auto test_controller = std::make_shared<TestController>();

    router  << R(GET, "/test", test_controller, show)
            << R(GET, "/test/json", test_controller, json_response)
            << R(POST, "/test/echo", test_controller, echo_post)
            << R(GET, "/test/worker-recovery", test_controller, worker_recovery);

    return router;
}

template<typename AsyncOp>
auto RunAsync(AsyncOp&& op) {
    boost::asio::io_context io_context;

    auto future = boost::asio::co_spawn(
        io_context,
        std::forward<AsyncOp>(op),
        boost::asio::use_future
    );

    io_context.run();
    return future.get();
}

bool IsServerRunning() {
    try {
        net::io_context io;
        beast::tcp_stream stream(io);
        tcp::resolver resolver(io);

        auto results = resolver.resolve(host_global, std::to_string(port_global));

        stream.expires_after(std::chrono::milliseconds(500));
        stream.connect(results);

        return true;
    }
    catch (...) {
        return false;
    }
}

class RoutingTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        if (test_http_server) {
            test_http_server->setRouter(BuildHttpRoutingTestRouter());
        }

        server_available_ = IsServerRunning();
    }

    void SetUp() override {
        if (!server_available_) {
            GTEST_SKIP() << "Server is not running";
        }
    }

    static bool server_available_;
};

bool RoutingTest::server_available_ = false;

TEST(RouterIsolationTest, RouteCollectionsAreIndependent) {
    brazier::Router router_a;
    brazier::Router router_b;

    auto controller = std::make_shared<RouterIsolationController>();

    router_a << R(GET, "/a", controller, route_a);
    router_b << R(GET, "/b", controller, route_b);

    const auto dispatch = [](brazier::Router& router, const std::string& target) {
        boost::asio::io_context io;
        Request request{ http::verb::get, target, 11 };
        Response response;

        auto result = boost::asio::co_spawn(io, router.handle_request(request, response), boost::asio::use_future);
       
        io.run();
        result.get();

        return std::make_pair(response.result_int(), response.body());
    };

    EXPECT_EQ(dispatch(router_a, "/a"), std::make_pair(200, std::string("route A")));
    EXPECT_EQ(dispatch(router_a, "/b").first, 404);
    EXPECT_EQ(dispatch(router_b, "/b"), std::make_pair(200, std::string("route B")));
    EXPECT_EQ(dispatch(router_b, "/a").first, 404);
}

TEST_F(RoutingTest, IsolatesRoutesAcrossServerInstances) {
    boost::asio::io_context probe_io;
    tcp::acceptor probe(probe_io, tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), 0));
    
    const auto isolated_port = probe.local_endpoint().port();

    probe.close();

    brazier::Router isolated_routes;

    auto controller = std::make_shared<RouterIsolationController>();

    isolated_routes << R(GET, "/isolated", controller, isolated);

    struct ServerGuard {
        std::shared_ptr<brazier::HttpServer> server;
        std::thread thread;

        ~ServerGuard() {
            if (server)
                server->stop();

            if (thread.joinable())
                thread.join();
        }
    } 

    guard{ std::make_shared<brazier::HttpServer>("127.0.0.1", isolated_port, std::move(isolated_routes)), {} };

    ASSERT_TRUE(guard.server->initialize());

    guard.thread = std::thread([server = guard.server] {
        try {
            server->run();
        }
        catch (const std::exception& e) {
            brazier::Logger::log("Isolated HTTP test server error: " + std::string(e.what()), "ERROR");
        }
    });

    bool ready = false;
    for (int attempt = 0; attempt < 30 && !ready; ++attempt) {
        try {
            boost::asio::io_context io;
            tcp::socket socket(io);

            socket.connect(tcp::endpoint(boost::asio::ip::make_address("127.0.0.1"), isolated_port));
            socket.close();

            ready = true;
        }
        catch (...) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
    }
    ASSERT_TRUE(ready);

    brazier::HttpClient client;
    client.set_timeout(std::chrono::seconds(5));

    const std::string server_a_url = "http://" + host_global + ":" + std::to_string(port_global);
    const std::string server_b_url = "http://127.0.0.1:" + std::to_string(isolated_port);

    const auto server_a_route = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
        co_return co_await client.get(server_a_url + "/test");
    });
    const auto server_a_other_route = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
        co_return co_await client.get(server_a_url + "/isolated");
    });
    const auto server_b_route = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
        co_return co_await client.get(server_b_url + "/isolated");
    });
    const auto server_b_other_route = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
        co_return co_await client.get(server_b_url + "/test");
    });

    EXPECT_EQ(server_a_route.result_int(), 200);
    EXPECT_EQ(server_a_other_route.result_int(), 404);
    EXPECT_EQ(server_b_route.result_int(), 200);
    EXPECT_EQ(server_b_other_route.result_int(), 404);
}

TEST_F(RoutingTest, WorkerResumesAfterHandlerExceptions) {
    brazier::HttpClient client;
    client.set_timeout(std::chrono::seconds(5));

    const auto url = "http://" + host_global + ":" + std::to_string(port_global) + "/test/worker-recovery";

    auto response = RunAsync([&]() -> net::awaitable<Response> {
        co_return co_await client.get(url);
    });

    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_EQ(response.body(), "worker resumed");
}

TEST_F(RoutingTest, AddRouteAndGet) {
    std::string host = host_global;
    std::string port = std::to_string(port_global);
    std::string base_url = "http://" + host + ":" + port;

    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(10));

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.get(base_url + "/test");
        });

        EXPECT_EQ(response.result_int(), 200);
        EXPECT_EQ(response.body(), "TestController show method called");
        EXPECT_EQ(response[boost::beast::http::field::content_type], "text/plain");
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, JsonResponse) {
    std::string host = host_global;
    std::string port = std::to_string(port_global);
    std::string base_url = "http://" + host + ":" + port;

    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.get(base_url + "/test/json");
        });

        EXPECT_EQ(response.result_int(), 200);
        EXPECT_EQ(response[boost::beast::http::field::content_type], "application/json");

        auto json = nlohmann::json::parse(response.body());
        EXPECT_EQ(json["status"], "success");
        EXPECT_EQ(json["message"], "JSON response from TestController");
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, PostWithBody) {
    std::string host = host_global;
    std::string port = std::to_string(port_global);
    std::string base_url = "http://" + host + ":" + port;

    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    nlohmann::json request_body = {
        {"name", "Test User"},
        {"age", 25},
        {"email", "test@example.com"}
    };

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.post(base_url + "/test/echo", request_body);
        });

        EXPECT_EQ(response.result_int(), 200);
        EXPECT_EQ(response[boost::beast::http::field::content_type], "application/json");

        auto response_json = nlohmann::json::parse(response.body());

        EXPECT_EQ(response_json["name"], "Test User");
        EXPECT_EQ(response_json["age"], 25);
        EXPECT_EQ(response_json["email"], "test@example.com");
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, NotFound) {
    std::string host = host_global;
    std::string port = std::to_string(port_global);
    std::string base_url = "http://" + host + ":" + port;

    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.get(base_url + "/nonexistent");
        });

        EXPECT_EQ(response.result_int(), 404);
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, ResponseTime) {
    std::string host = host_global;
    std::string port = std::to_string(port_global); 
    std::string base_url = "http://" + host + ":" + port;

    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    auto start = std::chrono::steady_clock::now();

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.get(base_url + "/test");
        });

        auto end = std::chrono::steady_clock::now();
        auto duration = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

        EXPECT_EQ(response.result_int(), 200);
        EXPECT_LT(duration.count(), 1000);
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, MultipleRequests) {
    std::string host = host_global;
    std::string port = std::to_string(port_global);
    std::string base_url = "http://" + host + ":" + port;

    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    boost::asio::io_context io_context;
    std::vector<std::future<brazier::Response>> futures;

    for (int i = 0; i < 10; ++i) {
        auto future = boost::asio::co_spawn(io_context,
            [&]() -> boost::asio::awaitable<brazier::Response> {
                co_return co_await client.get(base_url + "/test");
            },
            boost::asio::use_future
        );

        futures.push_back(std::move(future));
    }

    std::thread io_thread([&io_context]() { io_context.run(); });

    for (auto& future : futures) {
        try {
            auto response = future.get();

            EXPECT_EQ(response.result_int(), 200);
            EXPECT_EQ(response.body(), "TestController show method called");
        }
        catch (const std::exception& e) {
            FAIL() << "Request failed: " << e.what();
        }
    }

    io_context.stop();
    io_thread.join();
}

TEST_F(RoutingTest, PayloadTooLarge) {
    ASSERT_NE(test_http_server, nullptr);
    const std::size_t limit = test_http_server->getMaxBodySize();
    const std::size_t body_size = limit * 4;
    const std::string request =
        "POST /test/echo HTTP/1.1\r\n"
        "Host: " + host_global + "\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " + std::to_string(body_size) + "\r\n"
        "Connection: close\r\n\r\n";

    std::optional<Response> response;
    boost::system::error_code read_error;
    try {
        response = RunAsync([&]() -> net::awaitable<Response> {
            auto executor = co_await net::this_coro::executor;
            TcpClient client(executor, host_global, static_cast<std::uint16_t>(port_global));
            co_await client.connect();
            co_await client.send_raw(request);
            co_return co_await client.read_response();
        });
    }
    catch (const boost::system::system_error& error) {
        read_error = error.code();
    }

    if (response.has_value()) {
        EXPECT_EQ(response->result_int(), 413);
    }
    else {
        EXPECT_TRUE(IsPeerClosed(read_error)) << "Expected a 413 response or a closed connection; got " << read_error.message();
    }
}

TEST_F(RoutingTest, HeaderTooLarge) {
    ASSERT_NE(test_http_server, nullptr);
    const std::size_t limit = test_http_server->getMaxHeaderSize();
    const std::size_t header_size = limit * 4;
    const std::string request = "GET /test HTTP/1.1\r\n"
                                "Host: " + host_global + "\r\n"
                                "X-Huge: " + std::string(header_size, 'x') + "\r\n"
                                "Connection: close\r\n\r\n";

    std::optional<Response> response;
    boost::system::error_code read_error;
    try {
        response = RunAsync([&]() -> net::awaitable<Response> {
            auto executor = co_await net::this_coro::executor;

            TcpClient client(executor, host_global, static_cast<std::uint16_t>(port_global));

            co_await client.connect();
            co_await client.send_raw(request);

            co_return co_await client.read_response();
        });
    }
    catch (const boost::system::system_error& error) {
        read_error = error.code();
    }

    const bool acceptable = (response.has_value() && response->result_int() >= 400 && response->result_int() < 500) || (!response.has_value() && IsPeerClosed(read_error));

    EXPECT_TRUE(acceptable) << "Expected 4xx or a closed connection; got " << (response.has_value() ? response->result_int() : 0) << (read_error ? ", " + read_error.message() : "");
}

TEST_F(RoutingTest, ConnectionLimit) {
    ASSERT_NE(test_http_server, nullptr);

    const int limit = test_http_server->getMaxConnections();

    if (limit <= 0 || limit > 100) {
        GTEST_SKIP() << "max_connections=" << limit << " is not suitable. Set http.max_connections_testing to 10..100.";
    }

    net::io_context io;
    const auto run = [&io](auto&& operation) {
        io.restart();
        auto future = net::co_spawn(io, std::forward<decltype(operation)>(operation), net::use_future);
        io.run();

        return future.get();
    };

    std::vector<std::unique_ptr<TcpClient>> held;
    held.reserve(limit);

    for (int i = 0; i < limit; ++i) {
        auto client = std::make_unique<TcpClient>(io.get_executor(), host_global, static_cast<std::uint16_t>(port_global));

        ASSERT_NO_THROW(run([&]() -> net::awaitable<void> {
            co_await client->connect();
            co_await client->send_raw("GET /test HTTP/1.1\r\nHost: " + host_global + "\r\n");
        })) << "Connection " << i << " failed within limit " << limit;

        held.push_back(std::move(client));
    }

    auto extra = std::make_unique<TcpClient>(io.get_executor(), host_global, static_cast<std::uint16_t>(port_global));

    ASSERT_NO_THROW(run([&]() -> net::awaitable<void> {
        co_await extra->connect();
        co_await extra->send_raw( "GET /test HTTP/1.1\r\nHost: " + host_global + "\r\n" + "Connection: close\r\n\r\n");
    }));

    boost::system::error_code read_error;

    try {
        run([&]() -> net::awaitable<Response> {co_return co_await extra->read_response();});
    }
    catch (const boost::system::system_error& error) {
        read_error = error.code();
    }

    EXPECT_TRUE(IsPeerClosed(read_error))<< "Server accepted connection beyond limit " << limit << "; read result: " << read_error.message();
}

TEST_F(RoutingTest, ConnectionsReleasedAfterClose) {ASSERT_NE(test_http_server, nullptr);
    const int limit = test_http_server->getMaxConnections();

    if (limit <= 0 || limit > 100) {
        GTEST_SKIP() << "max_connections=" << limit << " is not suitable. Set http.max_connections_testing to 10..100.";
    }

    for (int i = 0; i < limit + 5; ++i) {
        const auto response = RunAsync([&]() -> net::awaitable<Response> {
            auto executor = co_await net::this_coro::executor;
            TcpClient client(executor, host_global, static_cast<std::uint16_t>(port_global));

            co_await client.connect();
            co_await client.send_raw("GET /test HTTP/1.1\r\n" "Host: " + host_global + "\r\n" + "Connection: close\r\n\r\n");

            co_return co_await client.read_response();
        });

        EXPECT_EQ(response.result_int(), 200) << "Iteration " << i;
    }
}

TEST_F(RoutingTest, ConnectionsReleasedAfterProtocolError) {
    ASSERT_NE(test_http_server, nullptr);

    const int limit = test_http_server->getMaxConnections();

    if (limit <= 0 || limit > 100) {
        GTEST_SKIP() << "max_connections=" << limit << " is not suitable. Set http.max_connections_testing to 10..100.";
    }

    for (int i = 0; i < limit + 5; ++i) {
        boost::system::error_code read_error;

        try {
            RunAsync([&]() -> net::awaitable<Response> {
                auto executor = co_await net::this_coro::executor;
                TcpClient client(executor, host_global, static_cast<std::uint16_t>(port_global));

                co_await client.connect();
                co_await client.send_raw("this is not an HTTP request\r\n\r\n");

                co_return co_await client.read_response();
            });
        }
        catch (const boost::system::system_error& error) {
            read_error = error.code();
        }

        ASSERT_TRUE(IsPeerClosed(read_error)) << "Malformed request was not closed at iteration " << i << "; read result: " << read_error.message();

        const auto response = RunAsync([&]() -> net::awaitable<Response> {
            auto executor = co_await net::this_coro::executor;
            TcpClient client(executor, host_global, static_cast<std::uint16_t>(port_global));

            co_await client.connect();
            co_await client.send_raw("GET /test HTTP/1.1\r\n" "Host: " + host_global + "\r\n" "Connection: close\r\n\r\n");

            co_return co_await client.read_response();
        });

        EXPECT_EQ(response.result_int(), 200) << "No response after protocol error " << i;
    }
}