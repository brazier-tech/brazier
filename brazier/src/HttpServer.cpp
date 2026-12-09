/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safyannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../include/brazier/HttpServer.hpp"

#include <utility>

 /**
  * @brief Constructs an HTTP server and creates its HTTP listener.
  * @param host Local address on which the server listens.
  * @param port Local TCP port on which the server listens.
  *
  * Delegates to the protected constructor with HTTP listener creation enabled.
  */
brazier::HttpServer::HttpServer(const std::string& host, std::uint16_t port)
    : HttpServer(host, port, true) {
}

/**
 * @brief Constructs an HTTP server with the supplied routes.
 * @param host Local address on which the server listens.
 * @param port Local TCP port on which the server listens.
 * @param routes Router containing the routes used by this server.
 *
 * Moves the supplied router into the base server and creates the HTTP listener.
 */
brazier::HttpServer::HttpServer(const std::string& host, std::uint16_t port, Router routes)
    : HttpServer(host, port, std::move(routes), true) {
}

/**
 * @brief Constructs the base server with optional HTTP listener creation.
 * @param host Local address associated with the server.
 * @param port Local TCP port associated with the server.
 * @param create_http_listener If true, opens, binds, and listens on the HTTP endpoint.
 *
 * The acceptor is associated with the server I/O context in either case. When
 * create_http_listener is false, no plaintext HTTP endpoint is opened or bound;
 * this mode is used by derived servers that provide their own listener.
 * A work guard is created when the HTTP listener is enabled.
 */
brazier::HttpServer::HttpServer(
    const std::string& host,
    std::uint16_t port,
    bool create_http_listener
)
    : acceptor_(io_),
    port_(port),
    host_(host) {
    if (create_http_listener) {
        tcp::endpoint endpoint(net::ip::make_address(host), port);

        acceptor_.open(endpoint.protocol());
        acceptor_.set_option(tcp::acceptor::reuse_address(true));
        acceptor_.bind(endpoint);
        acceptor_.listen();

        work_guard_ = std::make_unique<
            net::executor_work_guard<net::io_context::executor_type>
        >(io_.get_executor());
    }
}

/**
 * @brief Constructs the base server with routes and optional HTTP listener creation.
 * @param host Local address associated with the server.
 * @param port Local TCP port associated with the server.
 * @param routes Router containing the routes used by this server.
 * @param create_http_listener If true, opens, binds, and listens on the HTTP endpoint.
 *
 * Delegates listener and endpoint initialization to the other protected
 * constructor, then moves the supplied routes into the base server.
 */
brazier::HttpServer::HttpServer(const std::string& host, std::uint16_t port, Router routes, bool create_http_listener)
    : HttpServer(host, port, create_http_listener) {
    router_ = std::move(routes);
}

/**
 * @brief Replaces the router used to dispatch incoming HTTP requests.
 * @param router Router whose routes will be used by this server.
 *
 * Moves the supplied router into the server. Call this before request handling
 * begins; changing routes is not synchronized with concurrent request dispatch.
 */
void brazier::HttpServer::setRouter(Router router) {
    router_ = std::move(router);
}


/**
 * @brief Initializes the HTTP server and its shared dependencies.
 * @return True when initialization completes successfully; false if an exception occurs.
 *
 * Initializes the logger and signal handlers, registers configured filesystem
 * drivers, selects the default storage driver, initializes queue and cache
 * connections, and logs the endpoint. Connection failures handled inside
 * initializeConnections() are logged there and do not by themselves abort initialization.
 */
bool brazier::HttpServer::initialize() {
    try {
        Logger::init("debug.log");
        Logger::registerSignalHandlers();

        json drivers = ConfigManager::getGlobal().getJson("filesystem.drivers");

        for (auto& [name, cfg] : drivers.items()) {
            if (name == "default") continue;

            auto driver = std::make_shared<brazier::FileDriver>();
            driver->setRootPath(cfg.value("root", "./"));
            driver->initAsync();

            StorageManager::getInstance().registerDriver(name, driver);
        }

        std::string def = ConfigManager::getGlobal().getNested<std::string>("filesystem.default", "local");
        if (StorageManager::getInstance().hasDriver(def)) {
            StorageManager::getInstance().setDefaultDriver(def);
        }

        initializeConnections();
        Logger::log("Server initialized on " + host_ + ":" + std::to_string(port_), "SUCCESS");
        return true;
    }
    catch (const std::exception& e) {
        Logger::log("Initialization failed: " + std::string(e.what()), "ERROR");
        return false;
    }
}

/**
 * @brief Starts the HTTP accept loop, worker threads, and statistics reporting.
 *
 * Schedules the accept coroutine, creates worker threads that initialize the
 * engine and run the server I/O context, and starts a statistics thread. The
 * method blocks while joining the worker threads. Runtime exceptions are logged
 * and rethrown to the caller.
 */
void brazier::HttpServer::run() {
    try {
        net::co_spawn(io_, accept_loop(), net::detached);

        int threads_count = std::thread::hardware_concurrency();
        if (threads_count == 0) threads_count = 1;

        Logger::log("Starting " + std::to_string(threads_count) + " worker threads", "INFO");

        for (int i = 0; i < threads_count; ++i) {
            threads_.emplace_back([this] {
                brazier::Engine::init(io_);
                io_.run();
                });
        }

        shutdown_flag_.store(false, std::memory_order_release);
        stats_thread_ = std::thread([this] {
            while (!shutdown_flag_.load(std::memory_order_acquire)) {
                std::this_thread::sleep_for(10s);
                if (shutdown_flag_.load(std::memory_order_acquire)) break;

                Logger::log("STATS - Active connections: " + std::to_string(connection_count_.load()) +
                    ", Total requests: " + std::to_string(total_requests_.load()), "INFO");
            }
            });

        for (auto& t : threads_) {
            if (t.joinable()) {
                t.join();
            }
        }
    }
    catch (const std::exception& e) {
        Logger::log("Server run failed: " + std::string(e.what()), "ERROR");
        throw;
    }
}

/**
 * @brief Signals shutdown of the HTTP server.
 *
 * Sets the shutdown flag, releases the I/O work guard, stops the I/O context,
 * joins the statistics thread when it is running, and logs the stop event.
 */
void brazier::HttpServer::stop() {
    shutdown_flag_.store(true);

    work_guard_.reset();
    io_.stop();

    if (stats_thread_.joinable()) {
        stats_thread_.join();
    }
    Logger::log("Server stopped", "INFO");
}

/**
 * @brief Returns the configured local TCP port.
 * @return Port on which this server is configured to listen.
 */
std::uint16_t brazier::HttpServer::getPort() const {
    return port_;
}

/**
 * @brief Returns the configured local address.
 * @return Constant reference to the configured host address.
 */
const std::string& brazier::HttpServer::getHost() const {
    return host_;
}

/**
 * @brief Initializes connections to the configured queue and cache services.
 *
 * Attempts to connect to the queue using the nosql configuration and to the
 * cache using the redis configuration. Each connection failure is caught and
 * logged independently so failure of one service does not prevent attempting
 * the other connection.
 */
void brazier::HttpServer::initializeConnections() {
    try {
        Queue::connect(ConfigManager::getGlobal().get("nosql.host", "127.0.0.1"),
            ConfigManager::getGlobal().get("nosql.port", 6379));
    }
    catch (const std::exception& e) {
        Logger::log("Connection to queue failed: " + std::string(e.what()), "ERROR");
    }

    try {
        Cache::connect(ConfigManager::getGlobal().get("redis.host", "127.0.0.1"),
            ConfigManager::getGlobal().get("redis.port", 6379));
    }
    catch (const std::exception& e) {
        Logger::log("Connection to NOSQL database failed: " + std::string(e.what()), "ERROR");
    }
}

/**
 * @brief Reads requests from an accepted socket and sends routed HTTP responses.
 * @param socket Accepted TCP socket representing the client connection.
 * @return Awaitable that completes after the connection is closed.
 *
 * Tracks the active connection, applies socket options and an idle timeout,
 * processes keep-alive requests, dispatches each request through router_, and
 * writes the corresponding response. Connection errors are logged and the
 * active connection count is decremented before the coroutine returns.
 */
net::awaitable<void> brazier::HttpServer::handle_connection(tcp::socket socket) {
    connection_count_++;

    try {
        http::request<http::string_body> req;
        http::response<http::string_body> res;
        beast::flat_buffer buffer;
        bool keep_alive = true;

        socket.set_option(tcp::no_delay(true));
        socket.set_option(boost::asio::socket_base::keep_alive(true));

        net::steady_timer idle_timer(co_await net::this_coro::executor);
        const auto IDLE_TIMEOUT = std::chrono::seconds(ConfigManager::getGlobal().get("keep-alive-timeout", 60));
        bool timed_out = false;

        auto reset_timer = [&]() {
            idle_timer.expires_after(IDLE_TIMEOUT);
            idle_timer.async_wait([&](beast::error_code ec) {
                if (!ec) {
                    timed_out = true;
                    socket.cancel();
                }
                });
            };

        reset_timer();

        while (keep_alive && !timed_out) {
            beast::error_code ec;
            req = {};

            co_await http::async_read(socket, buffer, req, net::redirect_error(net::use_awaitable, ec));

            if (ec == http::error::end_of_stream) {
                break;
            }
            if (ec) {
                if (ec == net::error::operation_aborted) {
                    break;
                }
                throw boost::system::system_error(ec);
            }

            reset_timer();

            total_requests_++;
            keep_alive = req.keep_alive();

            res = {};
            res.version(req.version());
            res.keep_alive(keep_alive);
            res.set(http::field::connection, keep_alive ? "keep-alive" : "close");
            res.set(http::field::server, "brazier");

            co_await router_.handle_request(req, res);

            if (res.body().empty() && res.count(http::field::content_length) == 0) {
                res.content_length(0);
            }
            else if (!res.body().empty() && res.count(http::field::content_length) == 0) {
                res.content_length(res.body().size());
            }

            res.prepare_payload();

            co_await http::async_write(socket, res, net::use_awaitable);

            buffer.consume(buffer.size());

            if (!keep_alive) {
                break;
            }
        }

        idle_timer.cancel();

        beast::error_code ec;
        socket.shutdown(tcp::socket::shutdown_send, ec);
        socket.close(ec);
    }
    catch (const std::exception& e) {
        Logger::log("Connection error: " + std::string(e.what()), "ERROR");
    }
    catch (...) {
        Logger::log("Unknown connection error", "ERROR");
    }

    connection_count_--;
    co_return;
}

/**
 * @brief Accepts incoming HTTP connections and starts their handlers.
 * @return Awaitable that completes when the accept loop exits.
 *
 * Repeatedly accepts sockets from the HTTP acceptor and schedules each
 * connection handler on the server I/O context as a detached coroutine.
 */
net::awaitable<void> brazier::HttpServer::accept_loop() {
    for (;;) {
        tcp::socket socket = co_await acceptor_.async_accept(net::use_awaitable);
        net::co_spawn(io_, handle_connection(std::move(socket)), net::detached);
    }
}
