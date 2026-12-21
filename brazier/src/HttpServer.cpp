/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../include/brazier/HttpServer.hpp"

namespace brazier {

    HttpServer::HttpServer(const std::string& host, std::uint16_t port) : port_(port), host_(host) {}

    void HttpServer::setRouter(Router router) { router_ = std::move(router); }

    void HttpServer::prepare_protocol() {
        load_common_config_from_global();
        load_limits_from_config();
    }

    const char* HttpServer::protocol_name() const noexcept
    {
        return "HTTP";
    }

    HttpServer::HttpServer(const std::string& host, std::uint16_t port, Router routes) : port_(port), host_(host), router_(std::move(routes)) {}

    void HttpServer::open_listeners() {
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

    bool HttpServer::initialize() {
        try {
            Logger::init("debug.log");
            Logger::registerSignalHandlers();

            json drivers = ConfigManager::getGlobal().getJson("filesystem.drivers");

            for (auto& [name, cfg] : drivers.items()) {
                if (name == "default")
                    continue;

                auto driver = std::make_shared<FileDriver>();

                driver->setRootPath(cfg.value("root", "./"));
                driver->initAsync();
                StorageManager::getInstance().registerDriver(name, driver);
            }

            std::string def = ConfigManager::getGlobal().getNested<std::string>("filesystem.default", "local");

            if (StorageManager::getInstance().hasDriver(def)) {
                StorageManager::getInstance().setDefaultDriver(def);
            }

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

            Logger::log(std::string(protocol_name()) + " Server initialized on " + host_ + ":" + std::to_string(port_)
                + " [io_contexts=" + std::to_string(io_count) + ", acceptors=" + std::to_string(acceptors_.size()) + ", dispatch=" + (acceptors_.size() == 1 ? "round-robin" : "SO_REUSEPORT") + "]", "SUCCESS");

            return true;
        }
        catch (const std::exception& e) {
            Logger::log("Initialization failed: " + std::string(e.what()), "ERROR");

            return false;
        }
    }

    void HttpServer::run() {
        try {
            const int io_count = static_cast<int>(io_contexts_.size());
            const bool split_accept = acceptors_.size() == 1;

            pending_accept_operations_ = 2 * acceptors_.size();

            for (std::size_t i = 0; i < acceptors_.size(); ++i) {
                auto& acceptor = *acceptors_[i];
                auto loop = split_accept ? accept_and_dispatch(acceptor, 0) : accept_loop(acceptor);

                net::co_spawn(*io_contexts_[i], std::move(loop), [this](std::exception_ptr error) {
                    if (error)
                        Logger::log(std::string(protocol_name()) + " accept loop terminated with an exception", "ERROR");

                    accept_operation_finished();
                    });
            }

            for (auto& io : io_contexts_) {
                threads_.emplace_back([this, io_ptr = io.get()] {
                    Engine::init(*io_ptr);

                    for (;;) {
                        try {
                            io_ptr->run();

                            return;
                        }
                        catch (const std::exception& e) {
                            Logger::log(std::string(protocol_name()) + " handler exception: " + std::string(e.what()), "ERROR");
                        }
                        catch (...) {
                            Logger::log(std::string(protocol_name()) + " unknown handler exception", "ERROR");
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

            Logger::log(std::string(protocol_name()) + " Server stopped", "INFO");
        }
        catch (const std::exception& e) {
            Logger::log("Server run failed: " + std::string(e.what()), "ERROR");

            throw;
        }
    }

    void HttpServer::accept_operation_finished() {
        std::lock_guard<std::mutex> lock(shutdown_mutex_);

        if (--pending_accept_operations_ == 0)
            shutdown_cv_.notify_all();
    }

    void HttpServer::stop() {
        if (shutting_down_.exchange(true, std::memory_order_acq_rel)) {
            Logger::log(
                std::string(protocol_name()) + " Server stop() ignored (already stopping/stopped)", "INFO");

            return;
        }

        Logger::log(std::string(protocol_name()) + " Server stopping (graceful)...", "INFO");

        {
            std::lock_guard<std::mutex> lock(stats_mutex_);
            shutdown_flag_.store(true, std::memory_order_release);
        }

        stats_cv_.notify_one();
    }

    std::uint16_t HttpServer::getPort() const { return port_; }
    const std::string& HttpServer::getHost() const { return host_; }

    void HttpServer::initializeConnections() {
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

    net::awaitable<void> HttpServer::handle_connection(tcp::socket socket) {
        ConnectionSlotGuard slot_guard(connection_count_, shutdown_mutex_, shutdown_cv_);

        try {
            socket.set_option(tcp::no_delay(true));
            socket.set_option(boost::asio::socket_base::keep_alive(true));

            co_await serve_client(std::move(socket));
        }
        catch (const boost::system::system_error& e) {
            auto code = e.code();

            if (code != net::error::connection_reset && code != net::error::connection_aborted &&
                code != net::error::eof && code != net::error::operation_aborted &&
                code != net::error::broken_pipe) {
                Logger::log(std::string(protocol_name()) + " connection error: " + std::string(e.what()), "ERROR");
            }
        }
        catch (const std::exception& e) {
            Logger::log(std::string(protocol_name()) + " connection error: " + std::string(e.what()), "ERROR");
        }
        catch (...) {
            Logger::log(std::string(protocol_name()) + " unknown connection error", "ERROR");
        }

        co_return;
    }

    net::awaitable<void> HttpServer::serve_client(tcp::socket socket) {
        co_await process_requests(socket);

        beast::error_code ec;
        socket.shutdown(tcp::socket::shutdown_send, ec);
        socket.close(ec);
    }

    void HttpServer::load_common_config_from_global() {
        keep_alive_timeout_ = std::chrono::seconds(ConfigManager::getGlobal().get("protocol.keep_alive_timeout", 60));
        server_name_ = ConfigManager::getGlobal().get("protocol.server_name", std::string("brazier"));
    }

    void HttpServer::load_limits_from_config() {
        const int ram_mb = platform::get_system_memory_mb();

        const int testing_conn = ConfigManager::getGlobal().get("protocol.max_connections_testing", 0);
        const int testing_body = ConfigManager::getGlobal().get("protocol.max_body_size_testing", 0);
        const int testing_hdr = ConfigManager::getGlobal().get("protocol.max_header_size_testing", 0);

        const bool testing_mode = testing_conn > 0 || testing_body > 0 || testing_hdr > 0;

        if (testing_conn > 0) {
            max_connections_ = testing_conn;
        }
        else if (int value = ConfigManager::getGlobal().get("protocol.max_connections", 0); value > 0) {
            max_connections_ = value;
        }
        else {
            const int fd_limit = platform::get_fd_limit();
            max_connections_ = fd_limit * 8 / 10;
        }

        if (testing_body > 0) {
            max_body_size_ = testing_body;
        }
        else if (int value = ConfigManager::getGlobal().get("protocol.max_body_size", 0); value > 0) {
            max_body_size_ = value;
        }
        else {
            max_body_size_ = compute_max_body_size(ram_mb, max_connections_);
        }

        if (testing_hdr > 0) {
            max_header_size_ = testing_hdr;
        }
        else if (int value = ConfigManager::getGlobal().get("protocol.max_header_size", 0); value > 0) {
            max_header_size_ = value;
        }
        else {
            max_header_size_ = compute_max_header_size(ram_mb, max_connections_);
        }

        Logger::log(std::string(testing_mode ? "[TESTING] " : "") +
            std::string(protocol_name()) +
            " limits: max_connections=" + std::to_string(max_connections_) +
            ", max_body=" + std::to_string(max_body_size_ / 1024) + "KB" +
            ", max_header=" + std::to_string(max_header_size_ / 1024) + "KB" +
            " (RAM=" + std::to_string(ram_mb) + "MB)",
            testing_mode ? "WARNING" : "INFO");
    }

    int HttpServer::compute_max_body_size(int ram_mb, std::uint64_t max_conn) {
        constexpr int kBodyRamBudgetPct = 25;
        constexpr int kMinBody = 64 * 1024;
        constexpr int kMaxBodyCap = 16 * 1024 * 1024;

        if (max_conn == 0)
            max_conn = 1;

        const std::int64_t ram_bytes = static_cast<std::int64_t>(ram_mb) * 1024 * 1024;
        const std::int64_t budget = ram_bytes * kBodyRamBudgetPct / 100;
        const std::int64_t per_conn = budget / static_cast<std::int64_t>(max_conn);

        if (per_conn < kMinBody)
            return kMinBody;

        if (per_conn > kMaxBodyCap)
            return kMaxBodyCap;

        return static_cast<int>(per_conn);
    }

    int HttpServer::compute_max_header_size(int ram_mb, std::uint64_t max_conn) {
        constexpr int kHeaderRamBudgetPct = 1;
        constexpr int kMinHeader = 4 * 1024;
        constexpr int kMaxHeaderCap = 32 * 1024;

        if (max_conn == 0)
            max_conn = 1;

        const std::int64_t ram_bytes = static_cast<std::int64_t>(ram_mb) * 1024 * 1024;
        const std::int64_t budget = ram_bytes * kHeaderRamBudgetPct / 100;
        const std::int64_t per_conn = budget / static_cast<std::int64_t>(max_conn);

        if (per_conn < kMinHeader)
            return kMinHeader;

        if (per_conn > kMaxHeaderCap)
            return kMaxHeaderCap;

        return static_cast<int>(per_conn);
    }

    net::awaitable<void> HttpServer::accept_loop(tcp::acceptor& acceptor) {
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

    net::awaitable<void> HttpServer::accept_and_dispatch(tcp::acceptor& acceptor, int worker_begin) {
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