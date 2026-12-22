/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>

#include "../../../include/brazier/Core"
#include "../../../include/brazier/Http"

TEST(CorsTest, HandlesOptionsRequest) {
    brazier::Router router;

    auto controller = std::make_shared<brazier::Controller>();

    router << CORS("/test", controller);

    boost::asio::io_context io;
    Request request{ brazier::OPTIONS, "/test", 11 };
    Response response;

    auto result = boost::asio::co_spawn(io, router.handle_request(request, response), boost::asio::use_future);

    io.run();
    result.get();

    EXPECT_EQ(response.result(), http::status::ok);
    EXPECT_EQ(response[http::field::access_control_allow_origin], "*");
    EXPECT_EQ(response[http::field::access_control_allow_methods], "GET, POST, PUT, DELETE, OPTIONS");
}
