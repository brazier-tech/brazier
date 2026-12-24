/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "main.h"

std::shared_ptr<brazier::HttpServer> test_http_server;
std::shared_ptr<brazier::HttpsServer> test_https_server;
std::atomic<bool> server_ready{ false };
std::atomic<bool> https_server_ready{ false };
std::thread server_thread;
std::thread https_server_thread;

int port_global;
std::string host_global;
int https_port_global;
std::string https_host_global;

namespace {

    std::string normalizeHost(const std::string& host) {
        return (host == "0.0.0.0") ? "127.0.0.1" : host;
    }

    bool WaitForServer(const std::string& host, int port, int max_attempts = 30) {
        boost::asio::io_context io;
        boost::asio::ip::tcp::socket socket(io);
        boost::asio::ip::tcp::endpoint endpoint(boost::asio::ip::make_address(host), port);

        for (int i = 0; i < max_attempts; ++i) {
            boost::system::error_code ec;
            socket.connect(endpoint, ec);

            if (!ec) {
                socket.close();

                return true;
            }

            std::this_thread::sleep_for(std::chrono::milliseconds(200));
        }
        return false;
    }

} 

using json = nlohmann::json;

int main(int argc, char** argv) {
    setlocale(LC_ALL, ".ACP");

    try {
        testing::InitGoogleTest(&argc, argv);

        brazier::ConfigManager::initGlobal("config_test.json");
        brazier::ConfigManager::getGlobal().setAutoSave(false);

        bool kStartHttpServer = true;
		bool kStartHttpsServer = brazier::ConfigManager::getGlobal().getNested<bool>("https_server.enabled", false);

        host_global = normalizeHost(brazier::ConfigManager::getGlobal().get("server.host", std::string("127.0.0.1")));
        port_global = brazier::ConfigManager::getGlobal().get<int>("server.port", 3502);

        https_host_global = normalizeHost(brazier::ConfigManager::getGlobal().get("https_server.host", std::string("127.0.0.1")));
        https_port_global = brazier::ConfigManager::getGlobal().get<int>("https_server.port", 8443);

        if (kStartHttpServer) {
            test_http_server = std::make_shared<brazier::HttpServer>(host_global, port_global);

            server_thread = std::thread([]() {
                try {
                    if (!test_http_server->initialize()) {
                        brazier::Logger::log("Failed to init HTTP test server", "ERROR");

                        return;
                    }

                    server_ready = true;

                    brazier::Logger::log("HTTP test server initialized", "INFO");

                    test_http_server->run();
                }
                catch (const std::exception& e) {
                    brazier::Logger::log("HTTP test server error: " + std::string(e.what()), "ERROR");
                }
                });

            if (!WaitForServer(host_global, port_global))
                brazier::Logger::log("HTTP server failed to start within timeout", "ERROR");
        }

        if (kStartHttpsServer) {
            test_https_server = std::make_shared<brazier::HttpsServer>(https_host_global, https_port_global);

            https_server_thread = std::thread([]() {
                try {
                    if (!test_https_server->initialize()) {
                        brazier::Logger::log("Failed to init HTTPS test server", "ERROR");
                            
                        return;
                    }
                    https_server_ready = true;

                    brazier::Logger::log("HTTPS test server initialized", "INFO");

                    test_https_server->run();
                }
                catch (const std::exception& e) {
                    brazier::Logger::log("HTTPS test server error: " + std::string(e.what()), "ERROR");
                }
                });

            if (!WaitForServer(https_host_global, https_port_global)) {
                brazier::Logger::log("HTTPS server failed to start within timeout", "ERROR");
            }
        }

        int result = RUN_ALL_TESTS();

        if (test_http_server) 
            test_http_server->stop();

        if (test_https_server) 
            test_https_server->stop();

        if (server_thread.joinable())    
            server_thread.join();

        if (https_server_thread.joinable())
            https_server_thread.join();

        return result;
    }
    catch (const std::exception& e) {
        brazier::Logger::log("Exception: " + std::string(e.what()), "ERROR");

        return -1;
    }
}