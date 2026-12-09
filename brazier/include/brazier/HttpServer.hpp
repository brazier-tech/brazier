
/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safyannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */


#pragma once

#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/config.hpp>

#include <thread>
#include <vector>
#include <memory>
#include <atomic>
#include <cstdint>
#include <string>

#include "vendor/Handlers/ENV.hpp"
#include "Database/Queue.hpp"
#include "Database/Cache.hpp"
#include "Router/RouterRegisterer.hpp"
#include "Router/Router.hpp"
#include "Engine.hpp"
#include "Filesystem/Filesystem.hpp"
#include "vendor/ConfigManager.hpp"

namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
using tcp = net::ip::tcp;
using namespace std::chrono_literals;

namespace brazier {

    /**
     * @brief Asynchronous HTTP server with request routing and connection management.
     *
     * HttpServer provides the common server functionality for accepting HTTP
     * connections, dispatching requests through a Router, managing worker
     * threads, and tracking connection and request statistics.
     */
    class HttpServer {
    private:
        /** @brief I/O context used by the HTTP server. */
        net::io_context io_;

        /** @brief TCP acceptor used to accept incoming HTTP connections. */
        tcp::acceptor acceptor_;

        /** @brief Work guard that keeps the HTTP I/O context running. */
        std::unique_ptr<
            net::executor_work_guard<net::io_context::executor_type>
        > work_guard_;

        /**
         * @brief Handles an accepted HTTP connection.
         * @param socket TCP socket representing the accepted client connection.
         * @return Awaitable that completes when the connection handler finishes.
         */
        net::awaitable<void> handle_connection(tcp::socket socket);

        /**
         * @brief Continuously accepts incoming HTTP connections.
         * @return Awaitable that completes when the accept loop exits.
         */
        net::awaitable<void> accept_loop();

    protected:
        /** @brief Local TCP port configured for this server. */
        std::uint16_t port_;

        /** @brief Local address on which this server listens. */
        std::string host_;

        /** @brief Router used to dispatch incoming HTTP requests. */
        Router router_;

        /** @brief Worker threads executing the server's I/O context. */
        std::vector<std::thread> threads_;

        /** @brief Number of currently active client connections. */
        std::atomic<int> connection_count_{ 0 };

        /** @brief Total number of HTTP requests processed by this server. */
        std::atomic<int> total_requests_{ 0 };

        /** @brief Thread responsible for periodically logging server statistics. */
        std::thread stats_thread_;

        /** @brief Indicates whether the server is shutting down. */
        std::atomic<bool> shutdown_flag_{ false };

        /**
         * @brief Initializes connections to the configured queue and cache services.
         *
         * This protected method can also be used by derived server classes.
         */
        void initializeConnections();

        /**
         * @brief Constructs the base server and optionally creates its HTTP listener.
         * @param host Local address associated with the server.
         * @param port Local TCP port associated with the server.
         * @param create_http_listener If true, opens and binds the HTTP acceptor;
         *        if false, leaves the base HTTP listener unopened for a derived server.
         *
         * This constructor is protected so derived server implementations can
         * reuse the common server state without necessarily creating an HTTP listener.
         */
        HttpServer(const std::string& host, std::uint16_t port, bool create_http_listener);

        /**
         * @brief Constructs the base server with routes and optional HTTP listener creation.
         * @param host Local address associated with the server.
         * @param port Local TCP port associated with the server.
         * @param routes Router containing the routes used by this server.
         * @param create_http_listener If true, opens and binds the HTTP acceptor;
         *        if false, leaves the base HTTP listener unopened for a derived server.
         *
         * The routes are moved into the base server's router.
         */
        HttpServer(const std::string& host, std::uint16_t port, Router routes, bool create_http_listener);

    public:
        /**
         * @brief Creates an HTTP server that listens on the specified address and port.
         * @param host Local address on which the server listens.
         * @param port Local TCP port on which the server listens.
         */
        HttpServer(
            const std::string& host,
            std::uint16_t port
        );

        /**
         * @brief Creates an HTTP server with the specified request routes.
         * @param host Local address on which the server listens.
         * @param port Local TCP port on which the server listens.
         * @param routes Router containing the routes used by this server.
         */
        HttpServer(
            const std::string& host,
            std::uint16_t port,
            Router routes
        );

        /**
         * @brief Virtual destructor.
         *
         * Allows derived server instances to be destroyed safely through
         * a pointer to HttpServer.
         */
        virtual ~HttpServer() = default;

        /** @brief Replaces this server's router with the supplied routes. */
        void setRouter(Router router);

        /**
         * @brief Initializes the HTTP server and its configured dependencies.
         * @return True if initialization succeeds; otherwise false.
         */
        virtual bool initialize();

        /**
         * @brief Starts the HTTP server worker threads and processes connections.
         *
         * This function blocks while the server's I/O context is running.
         */
        virtual void run();

        /** @brief Signals shutdown and stops the HTTP server's I/O context. */
        virtual void stop();

        /**
         * @brief Returns the local TCP port configured for this server.
         * @return Configured server port.
         */
        std::uint16_t getPort() const;

        /**
         * @brief Returns the local address configured for this server.
         * @return Constant reference to the configured server address.
         */
        const std::string& getHost() const;
    };

    /** @brief Compatibility alias for HttpServer. */
    using Server = HttpServer;
}
