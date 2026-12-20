/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../include/brazier/HttpsServer.hpp"

namespace brazier {

    HttpsServer::HttpsServer(const std::string& host, unsigned short port) : HttpServer(host, static_cast<std::uint16_t>(port)) {}

    HttpsServer::HttpsServer(const std::string& host, unsigned short port, const TlsConfig& tls) : HttpServer(host, static_cast<std::uint16_t>(port)), tls_(tls), tls_config_from_user_(true) {}

    HttpsServer::HttpsServer(const std::string& host, unsigned short port, Router routes) : HttpServer(host, static_cast<std::uint16_t>(port), std::move(routes)) {}

    HttpsServer::HttpsServer(const std::string& host, unsigned short port, Router routes, const TlsConfig& tls) : HttpServer(host, static_cast<std::uint16_t>(port), std::move(routes)), tls_(tls), tls_config_from_user_(true) {}

    bool HttpsServer::initialize()
    {
        if (!HttpServer::initialize())
            return false;

        Logger::log("HTTPS server initialized on " + host_ + ":" + std::to_string(port_) + " [TLS]", "SUCCESS");
        return true;
    }


    void HttpsServer::prepare_protocol()
    {
        load_tls_config_from_global();

        ssl_ctx_ = std::make_shared<ssl::context>(ssl::context::tls_server);

        configure_tls();

        load_common_config_from_global();

        load_limits_from_config();
    }

    const char* HttpsServer::protocol_name() const noexcept
    {
        return "HTTPS";
    }

    int HttpsServer::compute_max_body_size(int ram_mb, std::uint64_t max_conn) {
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

    int HttpsServer::compute_max_header_size(int ram_mb, std::uint64_t max_conn) {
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



    void HttpsServer::load_common_config_from_global() {

        keep_alive_timeout_ = std::chrono::seconds(config.get("protocol.keep_alive_timeout", 60));
        server_name_ = config.get("protocol.server_name", std::string("brazier"));
        hsts_enabled_ = config.get("https_server.hsts.enabled", true);
        hsts_header_ = config.get("https_server.hsts.header", std::string("max-age=31536000"));

        static_headers_.clear();
        static_headers_ += "Server: " + server_name_ + "\r\n";

        if (hsts_enabled_)
            static_headers_ += "Strict-Transport-Security: " + hsts_header_ + "\r\n";

    }

    void HttpsServer::load_tls_config_from_global() {
        if (tls_config_from_user_)
            return;

        tls_.cert_pem = config.get("https_server.tls.cert_pem", std::string(""));
        tls_.key_pem = config.get("https_server.tls.key_pem", std::string(""));
        tls_.cert_file = config.get("https_server.tls.cert_file", std::string("server.crt"));
        tls_.key_file = config.get("https_server.tls.key_file", std::string("server.key"));
        tls_.ca_file = config.get("https_server.tls.ca_file", std::string(""));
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

    void HttpsServer::load_limits_from_config() {
        const int ram_mb = platform::get_system_memory_mb();

        const int testing_conn = config.get("protocol.max_connections_testing", 0);
        const int testing_body = config.get("protocol.max_body_size_testing", 0);
        const int testing_hdr = config.get("protocol.max_header_size_testing", 0);

        const bool testing_mode = testing_conn > 0 || testing_body > 0 || testing_hdr > 0;

        if (testing_conn > 0) {
            max_connections_ = testing_conn;
        }
        else if (int value = config.get("protocol.max_connections", 0); value > 0) {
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
            "Final HTTPS limits: max_connections=" + std::to_string(max_connections_) +
            ", max_body=" + std::to_string(max_body_size_ / 1024) + "KB" +
            ", max_header=" + std::to_string(max_header_size_ / 1024) + "KB" +
            " (RAM=" + std::to_string(ram_mb) + "MB)",
            testing_mode ? "WARNING" : "INFO");
    }

}
