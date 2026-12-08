
/*
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Gleb Safyannikov
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This file is part of brazier.
 *
 * brazier is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published by
 * the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * brazier is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with brazier; if not, see <https://www.gnu.org/licenses/>.
 */

#pragma once

#include "HttpServer.hpp"

#include <boost/beast/ssl.hpp>
#include <boost/asio/ip/tcp.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/asio/awaitable.hpp>
#include <boost/asio/redirect_error.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/detached.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/steady_timer.hpp>
#include <boost/asio/cancel_after.hpp>
#include <boost/config.hpp>

#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/pem.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <optional>
#include <shared_mutex>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "Platform/SocketOptions.hpp"
#include "Platform/SystemInfo.hpp"

#include "TLS/TicketKeyStore.hpp"
#include "Database/Queue.hpp"
#include "Database/Cache.hpp"
#include "Router/RouterRegisterer.hpp"
#include "Router/Router.hpp"
#include "Engine.hpp"
#include "Filesystem/Filesystem.hpp"
#include "vendor/ConfigManager.hpp"
#include "HttpServer.hpp"


namespace beast = boost::beast;
namespace http = beast::http;
namespace net = boost::asio;
namespace ssl = boost::asio::ssl;
using tcp = net::ip::tcp;
using namespace std::chrono_literals;

namespace brazier {

    /**
     * @brief Asynchronous HTTPS server with configurable TLS and HTTP routing.
     *
     * HttpsServer extends HttpServer with TLS support. Common server state,
     * routing, and lifecycle interface are inherited from HttpServer.
     */
    class HttpsServer : public HttpServer {
    public:
        /** @brief TLS settings used to configure the HTTPS listener. */
        struct TlsConfig {
            /** @brief Path to the PEM certificate chain file. */
            std::string cert_file;

            /** @brief Path to the PEM private key file. */
            std::string key_file;

            /** @brief Path to the CA file used to verify client certificates. */
            std::string ca_file;

            /** @brief In-memory PEM certificate chain; used instead of cert_file when set with key_pem. */
            /** @brief In-memory PEM certificate chain; used instead of cert_file when set with key_pem. */
            std::string cert_pem;

            /** @brief In-memory PEM private key paired with cert_pem. */
            std::string key_pem;

            /** @brief OpenSSL SSL_CONF commands and optional values applied to the server context. */
            std::vector<std::pair<std::string, std::string>> conf;

            /** @brief Whether a client certificate is required during the TLS handshake. */
            bool require_client_cert = false;

            /** @brief Whether a presented client certificate must be verified. */
            bool verify_client_cert = false;

            /** @brief Maximum time allowed for a TLS handshake. */
            std::chrono::seconds handshake_timeout{ 15 };
        };

    private:
        /** @brief Keep-alive idle timeout loaded from global configuration. */
        std::chrono::seconds keep_alive_timeout_{ 60 };

        /** @brief Maximum accepted request body size, in bytes. */
        int max_body_size_ = 1024 * 1024;

        /** @brief Maximum accepted request header size, in bytes. */
        int max_header_size_ = 8 * 1024;

        /** @brief Maximum number of simultaneous client connections. */
        int max_connections_ = 10000;

        /** @brief Worker I/O contexts used to process connections. */
        std::vector<std::unique_ptr<net::io_context>> io_contexts_;

        /** @brief TCP acceptors bound to the configured endpoint. */
        std::vector<std::unique_ptr<tcp::acceptor>> acceptors_;

        /** @brief Work guards that keep worker contexts alive until shutdown. */
        std::vector<std::unique_ptr<
            net::executor_work_guard<net::io_context::executor_type>
            >> work_guards_;

        /** @brief TLS context currently used for new handshakes. */
        std::shared_ptr<ssl::context> ssl_ctx_;

        /** @brief Protects access to the active TLS context during reload. */
        std::shared_mutex ssl_ctx_mutex_;

        /** @brief Protects coordination with the HTTPS statistics thread. */
        std::mutex stats_mutex_;

        /** @brief Wakes the HTTPS statistics thread when needed. */
        std::condition_variable stats_cv_;

        /** @brief Indicates that the server is shutting down and should stop accepting connections. */
        std::atomic<bool> shutting_down_{ false };

        /** @brief Protects waiting for active connections to drain. */
        std::mutex shutdown_mutex_;

        /** @brief Notifies shutdown when active connections have drained. */
        std::condition_variable shutdown_cv_;

        /** @brief Local TCP port on which the server listens. */
        unsigned short port_;
        /** @brief Local address on which the server listens. */
        std::string    host_;
        /** @brief Routes used to dispatch HTTP requests after TLS negotiation. */
        Router         router_;

        /** @brief Threads running server worker contexts. */
        std::vector<std::thread> threads_;

        /** @brief Current number of accepted, not-yet-released connections. */
        std::atomic<int> connection_count_{ 0 };
        /** @brief Total number of HTTP requests processed by this server. */
        std::atomic<int> total_requests_{ 0 };

        /** @brief TLS session-ticket encryption keys used by the OpenSSL context. */
        TicketKeyStore ticket_store_;

        /** @brief TLS configuration currently selected for the server. */
        TlsConfig tls_;

        /** @brief Whether TLS settings were explicitly supplied by the caller. */
        bool tls_config_from_user_ = false;

        struct ConnectionGuard {
            /** @brief Server whose active connection is guarded. */
            HttpsServer& srv;

            /**
             * @brief Creates a guard for an accepted server connection.
             * @param s Server whose connection count is released on destruction.
             */
            explicit ConnectionGuard(HttpsServer& s) noexcept
                : srv(s) {
            }

            /** @brief Releases the guarded connection from its server. */
            ~ConnectionGuard() {
                srv.release_connection();
            }

            /** @brief Copy construction is disabled to keep connection accounting unique. */
            ConnectionGuard(const ConnectionGuard&) = delete;

            /** @brief Copy assignment is disabled to keep connection accounting unique. */
            ConnectionGuard& operator=(const ConnectionGuard&) = delete;
        };

        /** @brief Server header value included in HTTP responses. */
        std::string server_name_ = "brazier";

        /** @brief Strict-Transport-Security header value when HSTS is enabled. */
        std::string hsts_header_ = "max-age=31536000";

        /** @brief Whether Strict-Transport-Security is added to responses. */
        bool hsts_enabled_ = true;

        /** @brief Preformatted static response headers. */
        std::string static_headers_;

    public:
        /**
         * @brief Creates an HTTPS server using TLS settings from global configuration.
         * @param host Local address on which the server listens.
         * @param port Local TCP port on which the server listens.
         */
        HttpsServer(const std::string& host, unsigned short port);

        /**
         * @brief Creates an HTTPS server with explicit TLS settings.
         * @param host Local address on which the server listens.
         * @param port Local TCP port on which the server listens.
         * @param tls TLS settings to use instead of loading them from global configuration.
         */
        HttpsServer(const std::string& host, unsigned short port, const TlsConfig& tls);

        /**
         * @brief Creates an HTTPS server with the specified routes.
         * @param host Address on which the server listens.
         * @param port Port on which the server listens.
         * @param routes Router containing the routes used by this server.
         */
        HttpsServer(const std::string& host, unsigned short port, Router routes);

        /**
         * @brief Creates an HTTPS server with the specified routes and TLS configuration.
         * @param host Address on which the server listens.
         * @param port Port on which the server listens.
         * @param routes Router containing the routes used by this server.
         * @param tls TLS configuration used by the server.
         */
        HttpsServer(const std::string& host, unsigned short port, Router routes, const TlsConfig& tls); 

        /**
         * @brief Replaces this server's router with the supplied router.
         * @param router Router whose routes will be used by this server.
         *
         * Call this before request handling begins. Replacing the router is not
         * synchronized with concurrent request dispatch.
         
        void setRouter(Router router);
        */

        /**
         * @brief Replaces the TLS configuration used by this server.
         * @param tls TLS settings to use during subsequent initialization or TLS reload.
         */
        void setTlsConfig(const TlsConfig& tls);

        /**
         * @brief Reloads TLS certificate and key data from the configured files.
         * @return True if the TLS context was replaced successfully; otherwise false.
         *
         * Returns false when no certificate and key file paths are configured.
         */
        bool reloadTls();

        /**
         * @brief Reconfigures TLS using the supplied settings.
         * @param new_tls TLS settings to apply to a replacement context.
         * @return True if the TLS context was replaced successfully; otherwise false.
         */
        bool reloadTls(const TlsConfig& new_tls);

        /**
         * @brief Loads configuration, prepares TLS, and binds the HTTPS listener.
         * @return True if initialization succeeds; false if an exception prevents initialization.
         */
        bool initialize() override;

        /**
         * @brief Starts the server worker threads and runs until shutdown.
         *
         * This call blocks while the worker threads process connections.
         */
        void run() override;

        /**
         * @brief Signals graceful shutdown and waits for active connections to drain.
         *
         * The drain wait is bounded; remaining I/O contexts are stopped after
         * the timeout expires.
         */
        void stop() override;

        /** @brief Returns the local TCP port configured for this server. */
        unsigned short     getPort() const;

        /** @brief Returns the local address configured for this server. */
        const std::string& getHost() const;

        /** @brief Returns the maximum number of simultaneous connections. */
        int getMaxConnections() const {
            return max_connections_;
        }

        /** @brief Returns the maximum accepted HTTP request body size, in bytes. */
        int getMaxBodySize() const {
            return max_body_size_;
        }

        /** @brief Returns the maximum accepted HTTP request header size, in bytes. */
        int getMaxHeaderSize() const {
            return max_header_size_;
        }

    private:
        /** @brief Initializes database-backed queue and cache connections. */
        void initializeConnections();

        /** @brief Loads shared HTTP and response-header settings from global configuration. */
        void load_common_config_from_global();

        /** @brief Loads TLS settings from global configuration unless explicitly supplied. */
        void load_tls_config_from_global();

        /** @brief Loads or calculates connection, body, and header limits. */
        void load_limits_from_config();

        /** @brief Configures the initialized TLS context using the current TLS settings. */
        void configure_tls();

        /**
         * @brief Applies server TLS options, certificates, and client-certificate policy.
         * @param ctx OpenSSL context to configure.
         */
        void configure_ssl_ctx(ssl::context& ctx);

        /**
         * @brief Applies configured OpenSSL SSL_CONF commands to a TLS context.
         * @param ctx OpenSSL context to configure.
         */
        void apply_ssl_conf(ssl::context& ctx);

        /**
         * @brief Loads a certificate chain and private key from in-memory PEM strings.
         * @param ctx OpenSSL context that receives the certificate and key.
         * @param cert_pem PEM-encoded leaf certificate followed by any chain certificates.
         * @param key_pem PEM-encoded private key matching the leaf certificate.
         */
        void load_cert_from_memory(
            ssl::context& ctx,
            const std::string& cert_pem,
            const std::string& key_pem
        );

        /** @brief Returns a shared pointer to the current TLS context under a shared lock. */
        std::shared_ptr<ssl::context> get_ssl_ctx();

        /** @brief Decrements the active-connection count and notifies shutdown waiters when it reaches zero. */
        void release_connection();

        /**
         * @brief Calculates the per-connection request-body limit from system memory.
         * @param ram_mb Available system memory in mebibytes.
         * @param max_conn Configured maximum number of concurrent connections.
         * @return Per-connection body limit in bytes, clamped to implementation limits.
         */
        static int compute_max_body_size(int ram_mb, int max_conn);

        /**
         * @brief Calculates the per-connection request-header limit from system memory.
         * @param ram_mb Available system memory in mebibytes.
         * @param max_conn Configured maximum number of concurrent connections.
         * @return Per-connection header limit in bytes, clamped to implementation limits.
         */
        static int compute_max_header_size(int ram_mb, int max_conn);

        /**
         * @brief Handles an accepted TCP connection using TLS and HTTP.
         * @param socket Accepted client socket to serve.
         * @return Awaitable that completes after the connection is closed or fails.
         */
        net::awaitable<void> handle_connection(tcp::socket socket);

        /**
         * @brief Continuously accepts connections on an acceptor.
         * @param acceptor Acceptor used to accept incoming connections.
         * @return Awaitable that completes when accepting is stopped.
         */
        net::awaitable<void> accept_loop(tcp::acceptor& acceptor);

        /**
         * @brief Accepts connections and distributes them over a worker-context range.
         * @param acceptor Acceptor used to accept incoming connections.
         * @param worker_begin First worker-context index in the dispatch range.
         * @return Awaitable that completes when accepting is stopped.
         */
        net::awaitable<void> accept_and_dispatch(
            tcp::acceptor& acceptor,
            int worker_begin
        );
    };

}
