/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <gtest/gtest.h>
#include <filesystem>
#include <random>
#include <thread>
#include <optional>
#include <boost/asio.hpp>
#include <boost/asio/co_spawn.hpp>
#include <boost/asio/use_awaitable.hpp>
#include <boost/asio/this_coro.hpp>

namespace fs = std::filesystem;

class TestBase : public ::testing::Test {
protected:
    fs::path createTempDir() {
        return createTempDir(fs::temp_directory_path());
    }

    fs::path createTempDir(const fs::path& parent) {
        static std::random_device rd;
        static std::mt19937 gen(rd());
        static std::uniform_int_distribution<> dist(100000, 999999);
        auto tempRoot = parent / ("brazier_test_" + std::to_string(dist(gen)));
        fs::create_directories(tempRoot);
        return tempRoot;
    }

    template <typename Awaitable>
    auto runAsync(Awaitable&& awaitable) -> typename std::decay_t<Awaitable>::value_type {
        boost::asio::io_context ctx;
        auto work = boost::asio::make_work_guard(ctx);
        std::thread t([&ctx]() { ctx.run(); });

        using ResultType = typename std::decay_t<Awaitable>::value_type;
        std::optional<ResultType> result;
        std::exception_ptr ex;

        boost::asio::co_spawn(ctx, std::forward<Awaitable>(awaitable),
            [&](std::exception_ptr e, ResultType res) {
                if (e) ex = e;
                else result = std::move(res);
                work.reset();
            });

        t.join();
        if (ex) std::rethrow_exception(ex);
        return std::move(*result);
    }

    void runAsyncVoid(auto&& awaitable) {
        boost::asio::io_context ctx;
        auto work = boost::asio::make_work_guard(ctx);
        std::thread t([&ctx]() { ctx.run(); });

        std::exception_ptr ex;
        boost::asio::co_spawn(ctx, std::forward<decltype(awaitable)>(awaitable),
            [&](std::exception_ptr e) {
                ex = e;
                work.reset();
            });

        t.join();
        if (ex) std::rethrow_exception(ex);
    }
};