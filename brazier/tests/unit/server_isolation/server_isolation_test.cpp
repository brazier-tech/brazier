/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>
#include <fstream>
#include "../filesystem/test_utils.hpp"
#include <brazier/HttpsServer.hpp>
#include <brazier/server.hpp>

class ServerConfigTest : public ::testing::Test {
protected:
    brazier::ConfigManager first{"config_test.json"};
};

TEST_F(ServerConfigTest, EachHttpsServerReadsItsOwnEndpoint) {
    brazier::ConfigManager second("config_test.json");
    first.set("https_server.port", 8123);
    second.set("https_server.port", 8234);
    brazier::HttpsServer a(first), b(second);
    EXPECT_EQ(a.getPort(), 8123);
    EXPECT_EQ(b.getPort(), 8234);
}

TEST_F(ServerConfigTest, InitializeReadsTheLimitsOfEachServer) {
    brazier::ConfigManager second("config_test.json");
    first.set("protocol.max_connections_testing", 7);
    second.set("protocol.max_connections_testing", 13);

    brazier::HttpsServer a(first, "127.0.0.1", 0), b(second, "127.0.0.1", 0);
    ASSERT_TRUE(a.initialize());
    ASSERT_TRUE(b.initialize());
    EXPECT_EQ(a.getMaxConnections(), 7);
    EXPECT_EQ(b.getMaxConnections(), 13);
}

TEST_F(ServerConfigTest, UsesDefaultPortWhenConfigHasNoPort) {
    ASSERT_TRUE(first.remove("https_server.port"));
    brazier::HttpsServer server(first);
    EXPECT_EQ(server.getPort(), 8443);
}

class ConfigFileTest : public TestBase {
protected:
    const std::filesystem::path root = createTempDir();
    void TearDown() override { std::filesystem::remove_all(root); }
};

TEST_F(ConfigFileTest, AbsoluteConfigPathsRemainIndependentAfterSaveAndReload) {
    const auto firstPath = root / "first.json";
    const auto secondPath = root / "second.json";
    std::ofstream(firstPath) << R"({"name":"first"})";
    std::ofstream(secondPath) << R"({"name":"second"})";

    brazier::ConfigManager first(firstPath.string()), second(secondPath.string());
    EXPECT_EQ(first.get("name", ""), "first");
    EXPECT_EQ(second.get("name", ""), "second");
    first.set("name", "updated");
    first.save();
    second.reload();
    EXPECT_EQ(second.get("name", ""), "second");
    first.reload();
    EXPECT_EQ(first.get("name", ""), "updated");
}

TEST_F(ConfigFileTest, SuppliedDriverLoadsConfigRelativeToItsRoot) {
    std::ofstream(root / "config.json") << R"({"name":"custom"})";
    auto driver = std::make_shared<brazier::FileDriver>();
    driver->setRootPath(root.string());

    const brazier::ConfigManager config("config.json", driver);
    EXPECT_EQ(config.get("name", ""), "custom");
}

class ServerStorageTest : public TestBase {
protected:
    const std::filesystem::path root = createTempDir();
    void TearDown() override { std::filesystem::remove_all(root); }
};

TEST_F(ServerStorageTest, SameDriverNameUsesDifferentDirectories) {
    brazier::ConfigManager first("config_test.json"), second("config_test.json");
    first.set("filesystem.drivers.local.root", (root / "one").string());
    second.set("filesystem.drivers.local.root", (root / "two").string());
    first.set<std::string>("filesystem.default", "local");
    second.set<std::string>("filesystem.default", "local");

    brazier::Server a(first, "127.0.0.1", 0), b(second, "127.0.0.1", 0);
    ASSERT_TRUE(a.initialize());
    ASSERT_TRUE(b.initialize());
    brazier::Filesystem left(a.storage()), right(b.storage());
    left.put("test.txt", "one");
    right.put("test.txt", "two");
    EXPECT_EQ(left.get("test.txt"), "one");
    EXPECT_EQ(right.get("test.txt"), "two");
}

TEST_F(ServerStorageTest, HttpsServersKeepTheirDefaultDriversSeparate) {
    brazier::ConfigManager first("config_test.json"), second("config_test.json");
    first.set("filesystem.drivers.local.root", (root / "one").string());
    second.set("filesystem.drivers.local.root", (root / "two").string());

    brazier::HttpsServer a(first, "127.0.0.1", 0), b(second, "127.0.0.1", 0);
    ASSERT_TRUE(a.initialize());
    ASSERT_TRUE(b.initialize());
    brazier::Filesystem left(a.storage()), right(b.storage());
    left.put("test.txt", "one");
    right.put("test.txt", "two");
    EXPECT_EQ(left.get("test.txt"), "one");
    EXPECT_EQ(right.get("test.txt"), "two");
    EXPECT_NE(a.storage().getDefaultDriver(), b.storage().getDefaultDriver());
}
