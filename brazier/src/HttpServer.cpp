/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../include/brazier/HttpServer.hpp"

namespace brazier {

    brazier::HttpServer::HttpServer(const std::string& host, std::uint16_t port) : port_(port), host_(host) {}

    void brazier::HttpServer::setRouter(Router router) {router_ = std::move(router);}

    void brazier::HttpServer::prepare_protocol(){}

    const char* HttpServer::protocol_name() const noexcept
    {
        return "HTTP";
    }

    brazier::HttpServer::HttpServer(const std::string& host, std::uint16_t port, Router routes) : port_(port), host_(host), router_(std::move(routes)) {}

    void brazier::HttpServer::open_listeners() {
        const tcp::endpoint endpoint(net::ip::make_address(host_), port_);
        std::size_t count = platform::has_reuse_port() ? io_contexts_.size() : 1;

        for (;;) {
            try {
                auto address = endpoint;
                std::vector<std::unique_ptr<tcp::acceptor>> listeners;

                for (std::size_t i = 0; i < count; ++i) {
                    auto acc = std::make_unique<tcp::acceptor>(*io_contexts_[i]);

                    acc->open(address.protocol());
                    acc->set_option(tcp::acceptor::reuse_address(true));

                    const auto fd = static_cast<platform::NativeSocket>(acc->native_handle());

                    if (count > 1 && !platform::set_reuse_port(fd))
                        throw std::runtime_error("SO_REUSEPORT failed on worker " + std::to_string(i));

                    if (platform::has_defer_accept() && !platform::set_defer_accept(fd, 1))
                        Logger::log("TCP_DEFER_ACCEPT failed", "WARNING");

                    acc->bind(address);
                    acc->listen();

                    if (address.port() == 0)
                        address = acc->local_endpoint();

                    listeners.push_back(std::move(acc));
                }

                acceptors_ = std::move(listeners);

                return;

            }
            catch (const std::runtime_error& e) {
                if (count == 1)
                    throw;

                Logger::log("Falling back to round-robin: " + std::string(e.what()), "WARNING");

                count = 1;
            }
        }
    }

    bool brazier::HttpServer::initialize() {
        try {
            Logger::init("debug.log");
            Logger::registerSignalHandlers();

            json drivers = ConfigManager::getGlobal().getJson("filesystem.drivers");

            for (auto& [name, cfg] : drivers.items()) {
                if (name == "default")
                    continue;

                auto driver = std::make_shared<brazier::FileDriver>();

                driver->setRootPath(cfg.value("root", "./"));
                driver->initAsync();
                StorageManager::getInstance().registerDriver(name, driver);
            }

            std::string def = ConfigManager::getGlobal().getNested<std::string>("filesystem.default", "local");

            if (StorageManager::getInstance().hasDriver(def)) {
                StorageManager::getInstance().setDefaultDriver(def);
            }
            keep_alive_timeout_ = std::chrono::seconds(ConfigManager::getGlobal().get("protocol.keep_alive_timeout", 60));

            max_connections_ = ConfigManager::getGlobal().get("protocol.max_connections", 10000);

           
            prepare_protocol();

           

            const std::size_t io_count = platform::get_thread_count();

            io_contexts_.reserve(io_count);
            work_guards_.reserve(io_count);

            for (int i = 0; i < io_count; ++i) {
                auto io = std::make_unique<net::io_context>();

                work_guards_.push_back(std::make_unique<net::executor_work_guard<net::io_context::executor_type>>(io->get_executor()));
                io_contexts_.push_back(std::move(io));
            }

            open_listeners();

            initializeConnections();

            Logger::log(
                std::string(protocol_name()) + " Server initialized on " + host_ + ":" + std::to_string(port_) + " [io_contexts=" + std::to_string(io_count) +
                ", acceptors=" + std::to_string(acceptors_.size()) + ", dispatch=" + (acceptors_.size() == 1 ? "round-robin" : "SO_REUSEPORT") + "]", "SUCCESS");

            return true;
        }
        catch (const std::exception& e) {
            Logger::log("Initialization failed: " + std::string(e.what()), "ERROR");

            return false;
        }
    }

    void brazier::HttpServer::run() {
        try {
            const int io_count = static_cast<int>(io_contexts_.size());
            const bool split_accept = acceptors_.size() == 1;

            pending_accept_operations_ = 2 * acceptors_.size();

            for (std::size_t i = 0; i < acceptors_.size(); ++i) {
                auto& acceptor = *acceptors_[i];
                auto loop = split_accept ? accept_and_dispatch(acceptor, 0) : accept_loop(acceptor);

                net::co_spawn(*io_contexts_[i], std::move(loop), [this](std::exception_ptr error) {
                    if (error)
                        Logger::log("HTTP accept loop terminated with an exception", "ERROR");

                    accept_operation_finished();
                    });
            }

            for (auto& io : io_contexts_) {
                threads_.emplace_back([io_ptr = io.get()] {
                    Engine::init(*io_ptr);

                    for (;;) {
                        try {
                            io_ptr->run();

                            return;
                        }
                        catch (const std::exception& e) {
                            Logger::log("HTTP handler exception: " + std::string(e.what()), "ERROR");
                        }
                        catch (...) {
                            Logger::log("Unknown HTTP handler exception", "ERROR");
                        }
                    }
                    });
            }

            Logger::log("Starting " + std::to_string(io_count) + " io_context(s) over " + std::to_string(threads_.size()) + " thread(s)", "INFO");

            {
                while (!shutdown_flag_.load(std::memory_order_acquire)) {
                    std::unique_lock<std::mutex> lock(stats_mutex_);

                    stats_cv_.wait_for(lock, std::chrono::seconds(10), [this] { return shutdown_flag_.load(std::memory_order_acquire); });

                    if (shutdown_flag_.load(std::memory_order_acquire))
                        break;

                    Logger::log("STATS - Active connections: " + std::to_string(connection_count_.load()) + ", Total requests: " + std::to_string(total_requests_.load()), "INFO");
                }
            }

            for (std::size_t i = 0; i < acceptors_.size(); ++i) {
                net::post(*io_contexts_[i], [this, i] {
                    boost::system::error_code ec;
                    acceptors_[i]->close(ec);
                    accept_operation_finished();
                    });
            }

            {
                std::unique_lock<std::mutex> lock(shutdown_mutex_);
                const bool drained = shutdown_cv_.wait_for(lock, std::chrono::seconds(10), [this] {
                    return pending_accept_operations_ == 0 && connection_count_.load(std::memory_order_acquire) == 0;
                    });

                if (!drained)
                    Logger::log("Graceful shutdown timeout: " + std::to_string(connection_count_.load()) + " active connections, " + std::to_string(pending_accept_operations_) + " outstanding accept operations", "WARNING");
            }

            for (auto& guard : work_guards_)
                guard->reset();

            for (auto& io : io_contexts_)
                io->stop();

            for (auto& t : threads_)
                if (t.joinable())
                    t.join();

            Logger::log(std::string(protocol_name()) + " Server stopped","INFO");
        }
        catch (const std::exception& e) {
            Logger::log("Server run failed: " + std::string(e.what()), "ERROR");

            throw;
        }
    }

    void brazier::HttpServer::accept_operation_finished() {
        std::lock_guard<std::mutex> lock(shutdown_mutex_);

        if (--pending_accept_operations_ == 0)
            shutdown_cv_.notify_all();
    }

    void brazier::HttpServer::stop() {
        if (shutting_down_.exchange(true, std::memory_order_acq_rel)) {
            Logger::log(
                std::string(protocol_name()) + " Server stop() ignored (already stopping/stopped)", "INFO");

            return;
        }

        Logger::log(std::string(protocol_name()) +" Server stopping (graceful)...","INFO");

        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            shutdown_flag_.store(true, std::memory_order_release);
        }

        stats_cv_.notify_one();
    }

    std::uint16_t brazier::HttpServer::getPort() const { return port_; }
    const std::string& brazier::HttpServer::getHost() const { return host_; }

    void brazier::HttpServer::initializeConnections() {
        try {
            std::string nosql_host = ConfigManager::getGlobal().get("nosql.host", "127.0.0.1");
            int nosql_port = ConfigManager::getGlobal().get("nosql.port", 6379);

            Queue::connect(nosql_host, nosql_port);
        }
        catch (const std::exception& e) {
            Logger::log("Connection to queue failed: " + std::string(e.what()), "ERROR");
        }

        try {
            std::string redis_host = ConfigManager::getGlobal().get("redis.host", "127.0.0.1");
            int redis_port = ConfigManager::getGlobal().get("redis.port", 6379);

            Cache::connect(redis_host, redis_port);
        }
        catch (const std::exception& e) {
            Logger::log("Connection to NOSQL database failed: " + std::string(e.what()), "ERROR");
        }
    }

    net::awaitable<void> brazier::HttpServer::handle_connection(tcp::socket socket) {

        ConnectionSlotGuard slot_guard(connection_count_, shutdown_mutex_, shutdown_cv_);

        try {
            http::request<http::string_body> req;
            http::response<http::string_body> res;
            beast::flat_buffer buffer;
            bool keep_alive = true;

            socket.set_option(tcp::no_delay(true));
            socket.set_option(boost::asio::socket_base::keep_alive(true));

            while (keep_alive) {
                beast::error_code ec;
                req = {};

                co_await http::async_read(socket, buffer, req, net::cancel_after(keep_alive_timeout_, net::redirect_error(net::use_awaitable, ec)));

                if (ec == http::error::end_of_stream)
                    break;

                if (ec) {
                    if (ec == net::error::operation_aborted)
                        break;

                    throw boost::system::system_error(ec);
                }

                total_requests_.fetch_add(1, std::memory_order_relaxed);
                keep_alive = req.keep_alive();

                res = {};
                res.version(req.version());
                res.keep_alive(keep_alive);
                res.set(http::field::connection, keep_alive ? "keep-alive" : "close");
                res.set(http::field::server, "brazier");

                co_await router_.handle_request(req, res);
                if (shutting_down_.load(std::memory_order_acquire)) {
                    keep_alive = false;
                    res.keep_alive(false);
                    res.set(http::field::connection, "close");
                }

                if (res.body().empty() && res.count(http::field::content_length) == 0) {
                    res.content_length(0);
                }
                else if (!res.body().empty() && res.count(http::field::content_length) == 0) {
                    res.content_length(res.body().size());
                }

                res.prepare_payload();
                co_await http::async_write(socket, res, net::use_awaitable);

                buffer.consume(buffer.size());

                if (!keep_alive)
                    break;
            }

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

        co_return;
    }

    net::awaitable<void> brazier::HttpServer::accept_loop(tcp::acceptor& acceptor) {
        for (;;) {
            if (shutting_down_.load(std::memory_order_acquire))
                co_return;

            beast::error_code ec;
            tcp::socket socket(acceptor.get_executor());
            co_await acceptor.async_accept(socket, net::redirect_error(net::use_awaitable, ec));

            if (ec) {
                if (ec == net::error::operation_aborted || shutting_down_.load(std::memory_order_acquire))
                    co_return;

                Logger::log("Accept error: " + ec.message(), "ERROR");

                continue;
            }

            if (shutting_down_.load(std::memory_order_acquire))
                co_return;

            std::uint64_t cur = connection_count_.load(std::memory_order_relaxed);
            bool reserved = false;

            do {
                if (cur >= max_connections_)
                    break;

                reserved = connection_count_.compare_exchange_weak(cur, cur + 1, std::memory_order_acq_rel, std::memory_order_relaxed);

            } while (!reserved);

            if (!reserved) {
                boost::system::error_code ignore;
                socket.close(ignore);

                continue;
            }

            try {
                net::co_spawn(acceptor.get_executor(), handle_connection(std::move(socket)), net::detached);
            }
            catch (...) {
                connection_count_.fetch_sub(1, std::memory_order_acq_rel);

                throw;
            }
        }
    }

    net::awaitable<void> brazier::HttpServer::accept_and_dispatch(tcp::acceptor& acceptor, int worker_begin) {
        const int worker_count = static_cast<int>(io_contexts_.size()) - worker_begin;

        if (worker_count <= 0)
            co_return;

        int next = 0;

        for (;;) {
            if (shutting_down_.load(std::memory_order_acquire))
                co_return;

            const int idx = worker_begin + (next++ % worker_count);

            tcp::socket socket(*io_contexts_[idx]);

            beast::error_code ec;
            co_await acceptor.async_accept(socket, net::redirect_error(net::use_awaitable, ec));

            if (ec) {
                if (ec == net::error::operation_aborted || shutting_down_.load(std::memory_order_acquire))
                    co_return;

                Logger::log("Accept error: " + ec.message(), "ERROR");

                continue;
            }

            if (shutting_down_.load(std::memory_order_acquire))
                co_return;

            std::uint64_t cur = connection_count_.load(std::memory_order_relaxed);
            bool reserved = false;

            do {
                if (cur >= max_connections_)
                    break;

                reserved = connection_count_.compare_exchange_weak(cur, cur + 1, std::memory_order_acq_rel, std::memory_order_relaxed);
            } while (!reserved);

            if (!reserved) {
                boost::system::error_code ignore;
                socket.close(ignore);

                continue;
            }
            try {
                net::co_spawn(*io_contexts_[idx], handle_connection(std::move(socket)), net::detached);
            }
            catch (const std::exception& e) {
                connection_count_.fetch_sub(1, std::memory_order_acq_rel);
                Logger::log("Coroutine spawn error: " + std::string(e.what()), "ERROR");
            }
            catch (...) {
                connection_count_.fetch_sub(1, std::memory_order_acq_rel);
                Logger::log("Unknown coroutine spawn error", "ERROR");
            }
        }
    }
}