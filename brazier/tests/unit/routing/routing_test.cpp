/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>
#include <string>
#include <thread>
#include <chrono>

#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/io_context.hpp>
#include <boost/asio/use_future.hpp>
#include <boost/asio/ip/tcp.hpp>

#include "../../../include/brazier/Core"
#include "../../../include/brazier/Http"

#include "main.h"
#include "tcp_test_client.hpp"

namespace beast = boost::beast;
namespace http = beast::http;

using namespace brazier;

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

    boost::asio::awaitable<void> test_delete(const Request& req, Response& res, const Params& params) {
        res.result(http::status::no_content);
        co_return;
    }

    boost::asio::awaitable<void> put_item(const Request& req, Response& res, const Params&) {
        res.result(http::status::ok);
        res.set(http::field::content_type, "application/json");
        res.body() = req.body();
        co_return;
    }

    boost::asio::awaitable<void> update_item(const Request& req, Response& res, const Params&) {
        res.result(http::status::ok);
        res.set(http::field::content_type, "application/json");
        res.body() = req.body();
        co_return;
    }

    boost::asio::awaitable<void> options_handler(const Request&, Response& res, const Params&) {
        res.result(http::status::no_content);
        res.set(http::field::allow, "GET, POST, PUT, PATCH, DELETE, OPTIONS");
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

    std::thread([&io_context]() { io_context.run(); }).detach();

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

std::string baseUrl() {
    return "http://" + host_global + ":" + std::to_string(port_global);
}

class RoutingTest : public ::testing::Test {
protected:
    static void SetUpTestSuite() {
        if (g_test_server) {
            g_test_server->setRouter(BuildHttpRoutingTestRouter());
        }

        server_available_ = IsServerRunning();
        http_url_base = baseUrl(); 

        auto test_controller = std::make_shared<TestController>();

        R(GET, "/test", test_controller, show);
        R(GET, "/test/json", test_controller, json_response);
        R(POST, "/test/echo", test_controller, echo_post);
        R(PUT, "/test/put_item", test_controller, put_item);
        R(PATCH, "/test/update_item", test_controller, update_item);
        R(DELETE_, "/test/delete", test_controller, test_delete);
        R(OPTIONS, "/test/options", test_controller, options_handler);
    }

    void SetUp() override {
        if (!server_available_) {
            GTEST_SKIP() << "Server is not running";
        }
    }

    static bool server_available_;
    static std::string http_url_base;
};

bool RoutingTest::server_available_ = false;
std::string RoutingTest::http_url_base = "";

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
        std::shared_ptr<brazier::Server> server;
        std::thread thread;

        ~ServerGuard() {
            if (server)
                server->stop();

            if (thread.joinable())
                thread.join();
        }
    } 
    
    guard{ std::make_shared<brazier::Server>("127.0.0.1", isolated_port, std::move(isolated_routes)), {} };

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

TEST_F(RoutingTest, RouteHead) {
    // TODO: HEAD is not implemented in Router yet — /test returns 404.
    //       When HEAD support is added:
    //         1) register R(HEAD, "/test", test_controller, show);
    //         2) in Server::handle_connection, clear res.body() for req.method()==head
    //            before http::async_write (otherwise the server sends a body,
    //            violating RFC 9110 §9.3.2);
    //         3) change the expected status below from 404 to 200 and uncomment
    //            the "after implementation" block.

    net::io_context io;
    beast::tcp_stream stream(io);
    tcp::resolver resolver(io);

    auto results = resolver.resolve(host_global, std::to_string(port_global));
    stream.connect(results);

    http::request<http::empty_body> req{ http::verb::head, "/test", 11 };
    req.set(http::field::host, host_global);
    req.set(http::field::connection, "close");
    http::write(stream, req);

    beast::flat_buffer buffer;
    http::response_parser<http::string_body> parser;
    parser.skip(true);   // HEAD: do not read a body even if Content-Length > 0

    boost::system::error_code ec;
    http::read(stream, buffer, parser, ec);

    ASSERT_FALSE(ec) << "Read failed: " << ec.message();
    ASSERT_TRUE(parser.is_done()) << "Incomplete HEAD response";

    auto& res = parser.get();

    // Current behavior: HEAD is not registered, so 404.
    EXPECT_EQ(res.result_int(), 404)
        << "HEAD is not implemented yet; expected 404 placeholder. "
        "See TODO at the top of the test when HEAD is implemented.";

    EXPECT_TRUE(res.body().empty())
        << "HEAD response must not contain a body, got "
        << res.body().size() << " bytes";

    // --- After HEAD is implemented: uncomment and remove the block above ---
    // EXPECT_EQ(res.result_int(), 200);
    // auto cl = res.find(http::field::content_length);
    // ASSERT_NE(cl, res.end()) << "HEAD response missing Content-Length";
    // EXPECT_EQ(std::stoul(std::string(cl->value())), 33u)
    //     << "Content-Length must match GET body size";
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
            co_return co_await client.get(http_url_base + "/test");
            });

        EXPECT_EQ(response.result_int(), 200);
        EXPECT_EQ(response.body(), "TestController show method called");
        EXPECT_EQ(response[boost::beast::http::field::content_type], "text/plain");
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, RoutePost) {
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
            co_return co_await client.post(http_url_base + "/test/echo", request_body);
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

TEST_F(RoutingTest, RoutePut) {
    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(10));

    nlohmann::json body = { {"name", "Put User"}, {"age", 30} };

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.put(http_url_base + "/test/put_item", body);
            });

        EXPECT_EQ(response.result_int(), 200);
        auto json = nlohmann::json::parse(response.body());
        EXPECT_EQ(json["name"], "Put User");
        EXPECT_EQ(json["age"], 30);
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, RoutePatch) {
    tcp_test::TcpClient c(host_global, port_global);
    ASSERT_TRUE(c.connect());

    std::string body = R"({"age":31})";

    std::string request =
        "PATCH /test/update_item HTTP/1.1\r\n"
        "Host: " + host_global + "\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n"
        "Connection: close\r\n"
        "\r\n" + body;

    ASSERT_TRUE(c.send_raw(request));

    auto res = c.read_response(5);
    ASSERT_TRUE(res.has_value()) << "No response to PATCH";

    EXPECT_EQ(res->result_int(), 200);
    EXPECT_EQ(res->body(), body);   

    auto json = nlohmann::json::parse(res->body());
    EXPECT_EQ(json["age"], 31);
}

TEST_F(RoutingTest, RouteDelete) {
    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(10));

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.del(http_url_base + "/test/delete");
            });

        EXPECT_EQ(response.result_int(), 204);
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, RouteOptions) {
    tcp_test::TcpClient c(host_global, port_global);
    ASSERT_TRUE(c.connect());

    ASSERT_TRUE(c.send_raw(
        "OPTIONS /test/options HTTP/1.1\r\n"
        "Host: " + host_global + "\r\n"
        "Connection: close\r\n\r\n"));

    auto res = c.read_response(5);
    ASSERT_TRUE(res.has_value()) << "No response to OPTIONS";

    EXPECT_EQ(res->result_int(), 204);

    auto allow = res->find(http::field::allow);
    ASSERT_NE(allow, res->end()) << "OPTIONS must include Allow header";
    EXPECT_NE(std::string(allow->value()).find("GET"), std::string::npos);
    EXPECT_NE(std::string(allow->value()).find("OPTIONS"), std::string::npos);
}

TEST_F(RoutingTest, PostOnGetRoute) {
    tcp_test::TcpClient c(host_global, port_global);
    ASSERT_TRUE(c.connect());

    std::string body = R"({"x":1})";
    ASSERT_TRUE(c.send_raw(
        "POST /test HTTP/1.1\r\n"
        "Host: " + host_global + "\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\n"
        "Connection: close\r\n\r\n" + body));

    auto res = c.read_response(5);
    ASSERT_TRUE(res.has_value());

    EXPECT_TRUE(res->result_int() == 405 || res->result_int() == 404);
    if (res->result_int() == 405) {
        auto allow = res->find(http::field::allow);
        ASSERT_NE(allow, res->end()) << "405 MUST include Allow header (RFC 9110)";
        EXPECT_NE(std::string(allow->value()).find("GET"), std::string::npos);
    }
}

TEST_F(RoutingTest, GetOnDeleteRoute) {
    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(10));

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.get(http_url_base + "/test/delete");
            });

        EXPECT_TRUE(response.result_int() == 405 || response.result_int() == 404) << "Got " << response.result_int();
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, JsonResponse) {
    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.get(http_url_base + "/test/json");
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


TEST_F(RoutingTest, NotFound) {
    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.get(http_url_base + "/nonexistent");
            });

        EXPECT_EQ(response.result_int(), 404);
    }
    catch (const std::exception& e) {
        FAIL() << "Request failed: " << e.what();
    }
}

TEST_F(RoutingTest, ResponseTime) {
    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    auto start = std::chrono::steady_clock::now();

    try {
        auto response = RunAsync([&]() -> boost::asio::awaitable<brazier::Response> {
            co_return co_await client.get(http_url_base + "/test");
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
    brazier::HttpClient client;
    client.set_verify_ssl(false);
    client.set_timeout(std::chrono::seconds(5));

    boost::asio::io_context io_context;
    std::vector<std::future<brazier::Response>> futures;

    for (int i = 0; i < 10; ++i) {
        auto future = boost::asio::co_spawn(io_context,
            [&]() -> boost::asio::awaitable<brazier::Response> {
                co_return co_await client.get(http_url_base + "/test");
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
    ASSERT_NE(g_test_server, nullptr);
    const std::size_t limit = g_test_server->getMaxBodySize();
    const std::size_t body_size = limit * 4;

    tcp_test::TcpClient c(host_global, port_global);
    ASSERT_TRUE(c.connect());

    std::string headers =
        "POST /ext/test HTTP/1.1\r\n"
        "Host: " + host_global + "\r\n"
        "Content-Type: application/json\r\n"
        "Content-Length: " + std::to_string(body_size) + "\r\n"
        "Connection: close\r\n\r\n";

    ASSERT_TRUE(c.send_raw(headers));
    auto res = c.read_response(5);

    if (res.has_value()) {
        EXPECT_EQ(res->result_int(), 413);
    }
    else {
        EXPECT_TRUE(c.is_connection_closed(2)) << "No response and connection not closed";
    }
}