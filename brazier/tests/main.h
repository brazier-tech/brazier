/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <gtest/gtest.h>
#include <memory>
#include <thread>
#include <chrono>
#include <atomic>
#include "../include/brazier/Core"
#include "../include/brazier/Http"
#include "../include/brazier/Engine.hpp"

void registerTestRoutes();

extern std::shared_ptr<brazier::Server> g_test_server;
extern std::atomic<bool> g_server_ready;
extern std::thread g_server_thread;

extern std::shared_ptr<brazier::HttpsServer> g_test_https_server;

extern int port_global;
extern std::string host_global;

extern int         https_port_global;
extern std::string https_host_global;

constexpr bool kStartHttpServer = true;
constexpr bool kStartHttpsServer = true;