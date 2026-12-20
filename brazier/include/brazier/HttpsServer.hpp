/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <boost/beast/core.hpp>
#include <boost/beast/http.hpp>
#include <boost/beast/version.hpp>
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
     * HttpsServer derives from HttpServer and adds TLS configuration,
     * certificate management, HTTPS listeners, and encrypted connection
     * handling. The common server interface is provided by the base class.
     *
     * @details The HTTPS implementation manages its TLS context and HTTPS
     * acceptors, performs TLS handshakes for accepted sockets, and forwards
     * decrypted HTTP requests to the configured router. Its constructors
     * initialize the HttpServer base without creating a plaintext HTTP
     * listener, leaving listener creation to the HTTPS implementation.
     */
    class HttpsServer : public HttpServer {
    public:
        /**
         * @brief TLS settings used to configure the HTTPS listener.
         *
         * Settings can be supplied by the caller or loaded from the global
         * configuration. Certificate material can be provided through PEM
         * files or through the in-memory PEM fields.
         */
        struct TlsConfig {
            /** @brief Path to the PEM certificate chain file. */
            std::string cert_file;

            /** @brief Path to the PEM private key file. */
            std::string key_file;

            /** @brief Path to the CA file used to verify client certificates. */
            std::string ca_file;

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
        std::vector<std::unique_ptr<tcp::acceptor>>   acceptors_;

        /** @brief Work guards that keep worker contexts alive until shutdown. */
        std::vector<std::unique_ptr<net::executor_work_guard<net::io_context::executor_type>>> work_guards_;

        /** @brief TLS context currently used for new handshakes. */
        std::shared_ptr<ssl::context> ssl_ctx_;

        /** @brief Protects access to the active TLS context during reload. */
        std::shared_mutex             ssl_ctx_mutex_;


        /** @brief Indicates that the server should stop its statistics loop. */
        std::atomic<bool> shutdown_flag_{ false };

        /** @brief Protects coordination with the HTTPS statistics thread. */
        std::mutex              stats_mutex_;

        /** @brief Wakes the HTTPS statistics thread when needed. */
        std::condition_variable stats_cv_;

        /** @brief Indicates that the server is shutting down and should stop accepting connections. */
        std::atomic<bool>       shutting_down_{ false };

        /** @brief Protects waiting for active connections to drain. */
        std::mutex              shutdown_mutex_;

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
        TlsConfig      tls_;

        /** @brief Whether TLS settings were explicitly supplied by the caller. */
        bool           tls_config_from_user_ = false;

        /**
         * @brief RAII guard that releases an HTTPS connection when its handler exits.
         *
         * The guard ensures that the active connection count is decremented
         * on normal completion and when a connection handler exits through an exception.
         */
        struct ConnectionGuard {
            /** @brief Server whose active connection is guarded. */
            HttpsServer& srv;

            /**
             * @brief Creates a guard for an accepted server connection.
             * @param s Server whose connection count is released on destruction.
             */
            explicit ConnectionGuard(HttpsServer& s) noexcept : srv(s) {}

            /** @brief Releases the guarded connection from its server. */
            ~ConnectionGuard() { srv.release_connection(); }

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
        bool        hsts_enabled_ = true;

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
         * synchronized with concurrent request dispatch. The supplied router
         * is moved into the server and is used to dispatch decrypted HTTP
         * requests received over HTTPS.
         */
        void setRouter(Router router);

        /**
         * @brief Replaces the TLS configuration used by this server.
         * @param tls TLS settings to use during subsequent initialization or TLS reload.
         *
         * Marks the configuration as explicitly supplied by the caller so
         * global TLS settings are not loaded over it during initialization.
         */
        void setTlsConfig(const TlsConfig& tls);

        /**
         * @brief Reloads TLS certificate and key data from the configured files.
         * @return True if the TLS context was replaced successfully; otherwise false.
         *
         * Reads the configured certificate and private-key files and delegates
         * context creation to reloadTls(const TlsConfig&). Returns false when
         * no usable file paths are configured or when loading/reconfiguration
         * fails. The currently active TLS context is retained on failure.
         */
        bool reloadTls();

        /**
         * @brief Reconfigures TLS using the supplied settings.
         * @param new_tls TLS settings to apply to a replacement context.
         * @return True if the TLS context was replaced successfully; otherwise false.
         *
         * Builds and configures a replacement SSL context before publishing it
         * under the TLS-context mutex. If configuration fails, the previous
         * active context remains in use.
         */
        bool reloadTls(const TlsConfig& new_tls);

        /**
         * @brief Loads configuration, prepares TLS, and binds the HTTPS listener.
         * @return True if initialization succeeds; false if an exception prevents initialization.
         *
         * Loads common response settings, TLS settings and connection limits,
         * configures the SSL context, then creates the worker I/O contexts,
         * work guards and HTTPS acceptors. Initialization errors are logged
         * and reported through the return value.
         */
        bool initialize() override;

        /**
         * @brief Starts the server worker threads and runs until shutdown.
         *
         * Schedules the HTTPS accept loops, starts one worker thread for each
         * I/O context, and starts the periodic statistics thread. Depending on
         * platform support, accepted connections are distributed through
         * SO_REUSEPORT or the round-robin dispatcher. This call blocks while
         * the worker threads process connections.
         */
        void run() override;

        /**
         * @brief Signals graceful shutdown and waits for active connections to drain.
         *
         * Stops new accepts, wakes the statistics thread, and releases worker
         * work guards. The drain wait is bounded; remaining I/O contexts are
         * stopped after the timeout expires.
         */
        void stop() override;

        /**
         * @brief Returns the local TCP port configured for this server.
         * @return Configured HTTPS server port.
         */
        unsigned short     getPort() const;

        /**
         * @brief Returns the local address configured for this server.
         * @return Constant reference to the configured server address.
         */
        const std::string& getHost() const;

        /**
         * @brief Returns the maximum number of simultaneous HTTPS connections.
         * @return Configured connection limit.
         */
        int getMaxConnections() const { return max_connections_; }

        /**
         * @brief Returns the maximum accepted HTTP request body size.
         * @return Body size limit in bytes.
         */
        int getMaxBodySize() const { return max_body_size_; }

        /**
         * @brief Returns the maximum accepted HTTP request header size.
         * @return Header size limit in bytes.
        /**
         * @brief Initializes database-backed queue and cache connections.
         *
         * Uses the shared connection settings from the global configuration.
         * Connection failures are logged and do not abort HTTPS initialization.
         */
        int getMaxHeaderSize() const { return max_header_size_; }
        /** @brief Initializes database-backed queue and cache connections. */
    private:
        /** @brief Initializes database-backed queue and cache connections. */
        void initializeConnections();

        /**
         * @brief Loads shared HTTP and response-header settings from global configuration.
         *
         * Reads keep-alive, server-name and HSTS settings and prepares the
         * static response-header block used for HTTPS responses.
         */
        void load_common_config_from_global();

        /**
         * @brief Loads TLS settings from global configuration unless explicitly supplied.
         *
         * Does not overwrite TLS settings previously supplied by the caller.
         * Loads certificate sources, client-certificate policy, handshake
         * timeout and optional OpenSSL SSL_CONF commands.
         */
        void load_tls_config_from_global();

        /**
         * @brief Loads or calculates connection, body, and header limits.
         *
         * Applies explicit configuration values when present; otherwise
         * calculates request limits from available system memory and the
         * configured connection capacity.
         */
        void load_limits_from_config();

        /**
         * @brief Configures the initialized TLS context using the current TLS settings.
         *
         * Validates that the SSL context exists and delegates its setup to
         * configure_ssl_ctx().
         */
        void configure_tls();

        /**
         * @brief Applies server TLS options, certificates, and client-certificate policy.
         * @param ctx OpenSSL context to configure.
         *
         * Configures protocol options and session behavior, attaches the
         * session-ticket key store, applies SSL_CONF commands, loads the
         * certificate and private key, and configures peer verification.
         */
        void configure_ssl_ctx(ssl::context& ctx);

        /**
         * @brief Applies configured OpenSSL SSL_CONF commands to a TLS context.
         * @param ctx OpenSSL context to configure.
         *
         * Applies each configured command and throws an exception if OpenSSL
         * rejects a command or cannot finish applying the configuration.
         */
        void apply_ssl_conf(ssl::context& ctx);

        /**
         * @brief Loads a certificate chain and private key from in-memory PEM strings.
         * @param ctx OpenSSL context that receives the certificate and key.
         * @param cert_pem PEM-encoded leaf certificate followed by any chain certificates.
         * @param key_pem PEM-encoded private key matching the leaf certificate.
         *
         * Parses the certificate chain and private key, installs them into the
         * supplied context, and verifies that the private key matches the
         * leaf certificate. Throws an exception if parsing or validation fails.
         */
        void load_cert_from_memory(ssl::context& ctx, const std::string& cert_pem, const std::string& key_pem);

        /**
         * @brief Returns a shared pointer to the current TLS context under a shared lock.
         * @return Shared ownership of the active SSL context.
         *
         * The returned shared pointer keeps the selected context alive while
         * a connection uses it, even if a later TLS reload replaces the active context.
         */
        std::shared_ptr<ssl::context> get_ssl_ctx();

        /**
         * @brief Decrements the active-connection count.
         *
         * Called by ConnectionGuard when a connection handler exits. Notifies
         * shutdown waiters when the active connection count reaches zero.
         */
        void release_connection();

        /**
         * @brief Calculates the per-connection request-body limit from system memory.
         * @param ram_mb Available system memory in mebibytes.
         * @param max_conn Configured maximum number of concurrent connections.
         * @return Per-connection body limit in bytes, clamped to implementation limits.
         *
         * Uses the configured body-memory budget divided by the maximum
         * connection count, then clamps the result to the supported minimum
         * and maximum body sizes.
         */
        static int compute_max_body_size(int ram_mb, int max_conn);

        /**
         * @brief Calculates the per-connection request-header limit from system memory.
         * @param ram_mb Available system memory in mebibytes.
         * @param max_conn Configured maximum number of concurrent connections.
         * @return Per-connection header limit in bytes, clamped to implementation limits.
         *
         * Uses the configured header-memory budget divided by the maximum
         * connection count, then clamps the result to the supported minimum
         * and maximum header sizes.
         */
        static int compute_max_header_size(int ram_mb, int max_conn);

        /**
         * @brief Handles an accepted TCP connection using TLS and HTTP.
         * @param socket Accepted client socket to serve.
         * @return Awaitable that completes after the connection is closed or fails.
         *
         * Performs the TLS handshake, reads and validates HTTP requests against
         * configured size limits, dispatches requests through the router,
         * writes responses and performs the TLS shutdown sequence. A
         * ConnectionGuard releases the active-connection count on exit.
         */
        net::awaitable<void> handle_connection(tcp::socket socket);

        /**
         * @brief Continuously accepts connections on an acceptor.
         * @param acceptor Acceptor used to accept incoming connections.
         * @return Awaitable that completes when accepting is stopped.
         *
         * Enforces the configured connection limit and schedules accepted
         * connection handlers on the acceptor's executor until shutdown.
         */
        net::awaitable<void> accept_loop(tcp::acceptor& acceptor);

        /**
         * @brief Accepts connections and distributes them over a worker-context range.
         * @param acceptor Acceptor used to accept incoming connections.
         * @param worker_begin First worker-context index in the dispatch range.
         * @return Awaitable that completes when accepting is stopped.
         *
         * Uses round-robin dispatch beginning at worker_begin, while enforcing
         * the connection limit and stopping when shutdown is requested.
         */
        net::awaitable<void> accept_and_dispatch(tcp::acceptor& acceptor,
            int worker_begin);
    };

}
