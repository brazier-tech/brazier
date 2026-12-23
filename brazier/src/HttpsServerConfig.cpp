/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../include/brazier/HttpsServer.hpp"

namespace brazier {

    HttpsServer::HttpsServer(const std::string& host, unsigned short port) : HttpServer(host, port) {}

    HttpsServer::HttpsServer(const std::string& host, unsigned short port, const TlsConfig& tls) : HttpServer(host, port), tls_(tls), tls_config_from_user_(true) {}

    HttpsServer::HttpsServer(const std::string& host, unsigned short port, Router routes) : HttpServer(host, port, std::move(routes)) {}

    HttpsServer::HttpsServer(const std::string& host, unsigned short port, Router routes, const TlsConfig& tls) : HttpServer(host, port, std::move(routes)), tls_(tls), tls_config_from_user_(true) {}

    void HttpsServer::prepare_protocol()
    {
        load_tls_config_from_global();

        ssl_ctx_ = std::make_shared<ssl::context>(ssl::context::tls_server);

        configure_tls();

        HttpServer::prepare_protocol();

        auto& config = ConfigManager::getGlobal();
        hsts_enabled_ = config.get("https_server.hsts.enabled", true);
        hsts_header_ = config.get("https_server.hsts.header", std::string("max-age=31536000"));
    }

    const char* HttpsServer::protocol_name() const noexcept {
        return "HTTPS";
    }

    void HttpsServer::setTlsConfig(const TlsConfig& tls) {
        tls_ = tls;
        tls_config_from_user_ = true;
    }

    void HttpsServer::load_tls_config_from_global() {
        if (tls_config_from_user_)
            return;

        auto& config = ConfigManager::getGlobal();
        tls_.cert_pem = config.get("https_server.tls.cert_pem", std::string(""));
        tls_.key_pem = config.get("https_server.tls.key_pem", std::string(""));

        tls_.cert_file = config.get("https_server.tls.cert_file", std::string("server.crt"));
        tls_.key_file = config.get("https_server.tls.key_file", std::string("server.key"));
        tls_.ca_file = config.get("https_server.tls.ca_file", std::string(""));

        tls_.require_client_cert = config.get("https_server.tls.require_client_cert", false);
        tls_.verify_client_cert = config.get("https_server.tls.verify_client_cert", false);

        tls_.handshake_timeout = std::chrono::seconds(config.get("https_server.tls.handshake_timeout", 15));

        tls_.conf.clear();

        try {
            json conf = config.getJson("https_server.tls.conf");

            if (conf.is_array()) {
                for (const auto& item : conf) {
                    if (!item.is_array() || item.empty() || item.size() > 2) {
                        throw std::runtime_error("https_server.tls.conf: each entry must be [command] or [command, value]");
                    }

                    std::string cmd = item[0].get<std::string>();
                    std::string val = item.size() > 1 ? item[1].get<std::string>() : "";

                    tls_.conf.emplace_back(std::move(cmd), std::move(val));
                }
            }
        }
        catch (const std::exception& e) {
            Logger::log("https_server.tls.conf not loaded: " + std::string(e.what()), "WARNING");
        }
    }
}
