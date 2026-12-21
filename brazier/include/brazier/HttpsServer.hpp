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
#include <shared_mutex>
#include <string>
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
namespace ssl = boost::asio::ssl;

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
        /** @brief TLS context currently used for new handshakes. */
        std::shared_ptr<ssl::context> ssl_ctx_;

        /** @brief Protects access to the active TLS context during reload. */
        std::shared_mutex ssl_ctx_mutex_;

        /** @brief TLS session-ticket encryption keys. */
        TicketKeyStore ticket_store_;

        /** @brief TLS configuration currently selected for the server. */
        TlsConfig tls_;

        /** @brief Whether TLS settings were explicitly supplied by the caller. */
        bool tls_config_from_user_ = false;

        /** @brief Strict-Transport-Security header value when HSTS is enabled. */
        std::string hsts_header_ = "max-age=31536000";

        /** @brief Whether Strict-Transport-Security is added to responses. */
        bool hsts_enabled_ = true;

        /** @brief Preformatted static response headers. */
        std::string static_headers_;

        /**
         * @brief Reference to the application's global configuration manager.
         *
         * Used to read HTTPS, TLS, and shared server settings during
         * initialization and configuration reloads.
         */
        ConfigManager& config = ConfigManager::getGlobal();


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

    protected:


        /**
         * @brief Prepares the HTTPS-specific resources before opening listeners.
         *
         * Creates or prepares the TLS context using the current TLS settings.
         * The base server calls this hook as part of initialization so the
         * HTTPS acceptors are not started before TLS is ready.
         */
        void prepare_protocol() override;

        /**
         * @brief Returns the protocol identifier for this server implementation.
         *
         * Allows the common server code to identify this listener as HTTPS
         * without depending on the concrete server class.
         *
         * @return Null-terminated protocol name; the returned string is owned
         *         by the implementation and must not be modified or freed.
         */
        const char* protocol_name() const noexcept override;

        /**
         * @brief Handles one accepted client connection over TLS.
         *
         * Uses the accepted TCP socket to establish a TLS session, then reads
         * and processes the HTTP traffic carried by that encrypted connection.
         * The operation is asynchronous and completes when the connection
         * handler finishes or the connection is closed.
         *
         * @param socket Accepted TCP socket for the client connection; ownership
         *               is transferred to this coroutine.
         * @return Awaitable operation representing the lifetime of the
         *         connection handler.
         */
        net::awaitable<void> handle_connection(tcp::socket socket) override;

    private:
        /**
         * @brief Loads TLS settings from global configuration unless explicitly supplied.
         *
         * Reads the TLS-related options from the global configuration manager
         * only when setTlsConfig() has not marked the configuration as
         * caller-supplied. This prevents global settings from overwriting an
         * explicit TlsConfig.
         */
        void load_tls_config_from_global();

        /**
         * @brief Applies the current TlsConfig to the server's TLS context.
         *
         * Prepares the SSL context and delegates the individual OpenSSL
         * options, certificate loading, and client-certificate policy to the
         * context configuration helpers.
         */
        void configure_tls();

        /**
         * @brief Configures an OpenSSL context with this server's TLS settings.
         *
         * Applies the server's TLS options, loads the configured certificate
         * and private key, and sets up CA/client-certificate verification
         * according to TlsConfig.
         *
         * @param ctx OpenSSL context to configure. The context is modified
         *            in place.
         */
        void configure_ssl_ctx(ssl::context& ctx);

        /**
         * @brief Applies the custom OpenSSL SSL_CONF commands from TlsConfig.
         *
         * Processes the command/value pairs in TlsConfig::conf and applies
         * them to the supplied context using OpenSSL's SSL_CONF interface.
         *
         * @param ctx TLS context to which the configured SSL options are applied.
         */
        void apply_ssl_conf(ssl::context& ctx);

        /**
         * @brief Loads a certificate chain and private key from in-memory PEM strings.
         *
         * Parses the supplied PEM data and installs the certificate chain and
         * matching private key into the given SSL context. This provides an
         * alternative to loading certificate material from files.
         *
         * @param ctx TLS context that receives the certificate and private key.
         * @param cert_pem Certificate-chain data in PEM format.
         * @param key_pem Private-key data in PEM format.
         */
        void load_cert_from_memory(
            ssl::context& ctx,
            const std::string& cert_pem,
            const std::string& key_pem);

        /**
         * @brief Returns the currently active TLS context.
         *
         * Acquires a shared lock while reading the context pointer so a
         * concurrent TLS reload cannot race with access to the active context.
         * The returned shared pointer keeps that context alive for its caller.
         *
         * @return Shared pointer to the active OpenSSL TLS context.
         */
        std::shared_ptr<ssl::context> get_ssl_ctx();

        /**
         * @brief Loads common HTTP/server settings from the global configuration.
         *
         * Reads shared settings that belong to the HTTP server layer rather
         * than to TLS itself, such as response-related options used by the
         * HTTPS implementation.
         */
        void load_common_config_from_global();

        /**
         * @brief Loads request-size limits or calculates suitable defaults.
         *
         * Updates the maximum accepted HTTP body and header sizes using the
         * configured values when available. When limits need to be derived,
         * the calculation helpers use system memory and the maximum
         * simultaneous connection count.
         */
        void load_limits_from_config();

        /**
         * @brief Calculates the maximum allowed HTTP request-body size.
         *
         * Derives a per-request body limit from the available memory and the
         * configured maximum number of concurrent connections.
         *
         * @param ram_mb Available system memory, in megabytes.
         * @param max_conn Maximum number of simultaneous client connections.
         * @return Calculated request-body limit in bytes.
         */
        static int compute_max_body_size(int ram_mb, std::uint64_t max_conn);

        /**
         * @brief Calculates the maximum allowed HTTP request-header size.
         *
         * Derives a per-request header limit from the available memory and the
         * configured maximum number of concurrent connections.
         *
         * @param ram_mb Available system memory, in megabytes.
         * @param max_conn Maximum number of simultaneous client connections.
         * @return Calculated request-header limit in bytes.
         */
        static int compute_max_header_size(int ram_mb, std::uint64_t max_conn);
    };

}
