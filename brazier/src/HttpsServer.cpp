/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../include/brazier/HttpsServer.hpp"

brazier::HttpsServer::HttpsServer(const std::string& host, unsigned short port) : port_(port), host_(host) {}

brazier::HttpsServer::HttpsServer(const std::string& host, unsigned short port, const TlsConfig& tls) : port_(port), host_(host), tls_(tls), tls_config_from_user_(true) {}

brazier::HttpsServer::HttpsServer(const std::string& host, unsigned short port, Router routes) : port_(port), host_(host), router_(std::move(routes)) {}

brazier::HttpsServer::HttpsServer(const std::string& host, unsigned short port, Router routes, const TlsConfig& tls) : port_(port), host_(host), router_(std::move(routes)), tls_(tls), tls_config_from_user_(true) {}

void brazier::HttpsServer::setRouter(Router router) {
    router_ = std::move(router);
}

void brazier::HttpsServer::setTlsConfig(const TlsConfig& tls) {
    tls_ = tls;
    tls_config_from_user_ = true;
}

void brazier::HttpsServer::open_listeners() {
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

        } catch (const std::runtime_error& e) {
            if (count == 1)
                throw;

            Logger::log("Falling back to round-robin: " + std::string(e.what()), "WARNING");

            count = 1;
        }
    }
}

bool brazier::HttpsServer::initialize() {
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

        load_common_config_from_global();
        load_tls_config_from_global();
        load_limits_from_config();

        ssl_ctx_ = std::make_shared<ssl::context>(ssl::context::tls_server);
        configure_tls();

        const int io_count = platform::get_thread_count();

        io_contexts_.reserve(io_count);
        work_guards_.reserve(io_count);

        for (int i = 0; i < io_count; ++i) {
            auto io = std::make_unique<net::io_context>();

            work_guards_.push_back(std::make_unique<net::executor_work_guard<net::io_context::executor_type>>(io->get_executor()));
            io_contexts_.push_back(std::move(io));
        }

        open_listeners();

        const bool split_accept = acceptors_.size() == 1;

        initializeConnections();

        Logger::log("HTTPS server initialized on " + host_ + ":" + std::to_string(port_) + " [TLS, io_contexts=" + std::to_string(io_count) + ", acceptors=" +
                    std::to_string(acceptors_.size()) + ", dispatch=" + (split_accept ? "round-robin" : "SO_REUSEPORT") + ", SO_REUSEPORT=" +
                    (split_accept ? "no" : "yes") + ", TCP_DEFER_ACCEPT=" + (platform::has_defer_accept() ? "yes" : "no") + "]", "SUCCESS");

        return true;
    }
    catch (const std::exception& e) {
        Logger::log("HTTPS initialization failed: " + std::string(e.what()), "ERROR");

        return false;
    }
}

void brazier::HttpsServer::run() {
    try {
        const int io_count = static_cast<int>(io_contexts_.size());
        const bool split_accept = acceptors_.size() == 1;

        if (split_accept) {
            net::co_spawn(*io_contexts_[0], accept_and_dispatch(*acceptors_[0], 0), net::detached);
        }
        else {
            for (int i = 0; i < io_count; ++i)
                net::co_spawn(*io_contexts_[i], accept_loop(*acceptors_[i]), net::detached);
        }

        Logger::log("Starting " + std::to_string(io_count) + " io_context(s) over " + std::to_string(io_count) + " thread(s), dispatch=" + (split_accept ? "round-robin" : "SO_REUSEPORT"), "INFO");

        for (auto& io : io_contexts_) {
            threads_.emplace_back([io_ptr = io.get()] {
                Engine::init(*io_ptr);

                for (;;) {
                    try {
                        io_ptr->run();

                        return;
                    }
                    catch (const std::exception& e) {
                        Logger::log("HTTPS handler exception: " + std::string(e.what()), "ERROR");
                    }
                    catch (...) {
                        Logger::log("Unknown HTTPS handler exception", "ERROR");
                    }
                }
            });
        }

        stats_thread_ = std::thread([this] {
            std::unique_lock<std::mutex> lock(stats_mutex_);
            while (!shutting_down_.load(std::memory_order_acquire)) {
                const bool woke = stats_cv_.wait_for(lock,std::chrono::seconds(10), [this] { return shutting_down_.load(std::memory_order_acquire); });

                if (woke)
                    break;

                lock.unlock();

                Logger::log("HTTPS STATS - Active connections: " + std::to_string(connection_count_.load()) + ", Total requests: " + std::to_string(total_requests_.load()), "INFO");
                
                lock.lock();
            }
            });

        for (auto& t : threads_)
            if (t.joinable())
                t.join();

        if (stats_thread_.joinable())
            stats_thread_.join();

        Logger::log("HTTPS server stopped", "INFO");
    }
    catch (const std::exception& e) {
        Logger::log("HTTPS server run failed: " + std::string(e.what()), "ERROR");

        throw;
    }
}

void brazier::HttpsServer::stop() {
    Logger::log("HTTPS server stopping (graceful)...", "INFO");

    {
        std::lock_guard<std::mutex> lock(stats_mutex_);
        shutting_down_.store(true, std::memory_order_release);
    }
    stats_cv_.notify_all();

    for (auto& acc : acceptors_) {
        boost::system::error_code ignore;
        acc->close(ignore);
    }

    for (auto& wg : work_guards_) wg->reset();

    {
        std::unique_lock<std::mutex> lock(shutdown_mutex_);
        const bool drained = shutdown_cv_.wait_for(lock, std::chrono::seconds(10), [this] { return connection_count_.load(std::memory_order_acquire) == 0;});

        if (!drained)
            Logger::log("Graceful shutdown timeout: " + std::to_string(connection_count_.load()) + " connections still active, forcing stop", "WARNING");
    }

    for (auto& io : io_contexts_) io->stop();

    Logger::log("HTTPS server stop() signaled", "INFO");
}

unsigned short brazier::HttpsServer::getPort() const { return port_; }
const std::string& brazier::HttpsServer::getHost() const { return host_; }

void brazier::HttpsServer::release_connection() {
    if (connection_count_.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        std::lock_guard<std::mutex> lock(shutdown_mutex_);

        shutdown_cv_.notify_all();
    }
}