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

#include "../include/brazier/Core"
#include "../include/brazier/Http"
#include "../include/brazier/Engine.hpp"
#include "BenchmarkController.hpp"
#include "main.h"
#include <future>

using namespace brazier;

int main() {
    try {
        const auto& CONF = app::configuration();
        auto benchmark_controller = std::make_shared<BenchmarkController>();

        R(GET, "/test", benchmark_controller, test);

        std::string https_server_host = CONF.get("https_server.host", "0.0.0.0");
        auto https_server_port = CONF.getPort("https_server.port", 8443);

        brazier::Logger::log("HTTPS server: " + https_server_host + ":" + std::to_string(https_server_port), "INFO");

        brazier::HttpsServer::TlsConfig tls;
        tls.cert_file = "app/certs/server.crt";
        tls.key_file = "app/certs/server.key";
        brazier::HttpsServer https_server(https_server_host, https_server_port, tls, &CONF);

        if (!https_server.initialize())
            return 1;

        std::string server_host = CONF.get("server.host", "0.0.0.0");
        auto server_port = CONF.getPort("server.port", 3502);

        brazier::Server http_server(server_host, server_port, &CONF);
        brazier::Logger::log("HTTP server: " + server_host + ":" + std::to_string(server_port), "INFO");

        if (!http_server.initialize())
            return 1;

        auto https_task = std::async(std::launch::async, [&https_server] { https_server.run(); });

        std::future<void> http_task;

        try {
            http_task = std::async(std::launch::async, [&http_server] { http_server.run(); });
            std::string command;

            while (std::getline(std::cin, command)) {
                if (command == "reload")
                    https_server.reloadTls();

                if (command == "quit")
                    break;
            }
        }
        catch (...) {
            http_server.stop();
            https_server.stop();
            throw;
        }

        http_server.stop();
        https_server.stop();
        http_task.get();
        https_task.get();

        return 0;

    }
    catch (const std::exception& e) {
        brazier::Logger::log(std::string(e.what()), "ERROR");
        return 1;
    }
}
