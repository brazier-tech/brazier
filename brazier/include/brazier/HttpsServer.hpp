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
        /** @brief TLS context used for new handshakes. */
        std::shared_ptr<ssl::context> ssl_ctx_;

        /** @brief Protects access to the active TLS context during reload. */
        mutable std::shared_mutex ssl_ctx_mutex_;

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

        ConfigManager& config = ConfigManager::getGlobal();


    public:
        HttpsServer(const std::string& host, unsigned short port);

        HttpsServer(const std::string& host, unsigned short port, const TlsConfig& tls);

        HttpsServer(const std::string& host, unsigned short port, Router routes);

        HttpsServer(const std::string& host, unsigned short port, Router routes, const TlsConfig& tls);

        /** @brief Replaces the TLS configuration used by this server. */
        void setTlsConfig(const TlsConfig& tls);

        /** @brief Reloads TLS certificate and key data from the configured files. */
        bool reloadTls();

        /** @brief Reconfigures TLS using the supplied settings. */
        bool reloadTls(const TlsConfig& new_tls);

        /** @brief Configures TLS, then initializes the common HttpServer infrastructure. */
        bool initialize() override;

    protected:


        /**
         * @brief Initializes TLS before the common TCP listener is opened.
         */
        void prepare_protocol() override;

        const char* protocol_name() const noexcept override;

        /** @brief Performs TLS handshake and then dispatches the HTTP request. */
        net::awaitable<void> handle_connection(tcp::socket socket) override;

    private:
        /** @brief Loads TLS settings from global configuration unless explicitly supplied. */
        void load_tls_config_from_global();

        /** @brief Configures the initialized TLS context using the current TLS settings. */
        void configure_tls();

        /** @brief Applies server TLS options, certificates and client-certificate policy. */
        void configure_ssl_ctx(ssl::context& ctx);

        /** @brief Applies configured OpenSSL SSL_CONF commands to a TLS context. */
        void apply_ssl_conf(ssl::context& ctx);

        /** @brief Loads a certificate chain and private key from in-memory PEM strings. */
        void load_cert_from_memory(
            ssl::context& ctx,
            const std::string& cert_pem,
            const std::string& key_pem);

        /** @brief Returns the active TLS context under a shared lock. */
        std::shared_ptr<ssl::context> get_ssl_ctx();

        /** @brief Loads shared HTTP settings not handled by HttpServer::initialize(). */
        void load_common_config_from_global();

        /** @brief Loads or calculates request body/header limits. */
        void load_limits_from_config();

        /** @brief Calculates the per-connection request-body limit. */
        static int compute_max_body_size(int ram_mb, std::uint64_t max_conn);

        /** @brief Calculates the per-connection request-header limit. */
        static int compute_max_header_size(int ram_mb, std::uint64_t max_conn);
    };

}
