/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>
#include <fstream>
#include <type_traits>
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
    brazier::HttpsServer firstServer(first);
    brazier::HttpsServer secondServer(second);

    EXPECT_EQ(firstServer.getPort(), 8123);
    EXPECT_EQ(secondServer.getPort(), 8234);
}

TEST_F(ServerConfigTest, InitializeReadsTheLimitsOfEachServer) {
    brazier::ConfigManager second("config_test.json");
    first.set("protocol.max_connections_testing", 7);
    second.set("protocol.max_connections_testing", 13);

    brazier::HttpsServer firstServer("127.0.0.1", 0, &first);
    brazier::HttpsServer secondServer("127.0.0.1", 0, &second);

    ASSERT_TRUE(firstServer.initialize());
    ASSERT_TRUE(secondServer.initialize());

    EXPECT_EQ(firstServer.getMaxConnections(), 7);
    EXPECT_EQ(secondServer.getMaxConnections(), 13);
}

TEST_F(ServerConfigTest, UsesDefaultPortWhenConfigHasNoPort) {
    ASSERT_TRUE(first.remove("https_server.port"));
    brazier::HttpsServer server(first);
    EXPECT_EQ(server.getPort(), 8443);
}

TEST_F(ServerConfigTest, InvalidPortsAreRejectedBeforeBinding) {
    for (const auto& value : {nlohmann::json(-1), nlohmann::json(65536), nlohmann::json(70000), nlohmann::json(1.5), nlohmann::json("invalid")}) {
        first.set("server.port", value);
        first.set("https_server.port", value);
        EXPECT_THROW(brazier::Server{first}, std::invalid_argument);
        EXPECT_THROW(brazier::HttpsServer{first}, std::invalid_argument);
    }
}

TEST_F(ServerConfigTest, PortRangeIncludesBothBoundaries) {
    first.set("server.port", 0);
    first.set("https_server.port", 65535);
    EXPECT_EQ(first.getPort("server.port", 8080), 0);
    EXPECT_EQ(first.getPort("https_server.port", 8443), 65535);
}

TEST_F(ServerConfigTest, ExplicitEndpointsAllowAnOwnedFallbackConfig) {
    brazier::Server http("127.0.0.1", 0);
    brazier::HttpsServer https("127.0.0.1", 0);
    EXPECT_NE(http.getPort(), 0);
    EXPECT_EQ(https.getHost(), "127.0.0.1");
}

TEST_F(ServerConfigTest, TemporaryConfigsCannotBeBorrowed) {
    EXPECT_FALSE((std::is_constructible_v<brazier::Server, brazier::ConfigManager&&>));
    EXPECT_FALSE((std::is_constructible_v<brazier::HttpsServer, brazier::ConfigManager&&>));
}

class ConfigFileTest : public TestBase {
protected:
    // The Windows relative-path tests resolve paths on the working drive.
    const std::filesystem::path root = createTempDir(std::filesystem::current_path());

    void TearDown() override {
        std::filesystem::remove_all(root);
    }
};

TEST_F(ConfigFileTest, AbsoluteConfigPathsRemainIndependentAfterSaveAndReload) {
    const auto firstPath = root / "first.json";
    const auto secondPath = root / "second.json";
    std::ofstream(firstPath) << R"({"name":"first"})";
    std::ofstream(secondPath) << R"({"name":"second"})";

    brazier::ConfigManager first(firstPath.string());
    brazier::ConfigManager second(secondPath.string());
    EXPECT_EQ(first.get("name", ""), "first");
    EXPECT_EQ(second.get("name", ""), "second");
    first.set("name", "updated");
    first.save();
    second.reload();
    EXPECT_EQ(second.get("name", ""), "second");
    first.reload();
    EXPECT_EQ(first.get("name", ""), "updated");
}

TEST_F(ConfigFileTest, AutoSavePersistsChangesAndRemovals) {
    const auto path = (root / "saved.json").string();
    brazier::ConfigManager config(path);
    config.setAutoSave(true);
    config.set("server.port", 8123);
    brazier::ConfigManager reloaded(path);
    EXPECT_EQ(reloaded.getPort("server.port", 8080), 8123);
    ASSERT_TRUE(config.remove("server.port"));
    reloaded.reload();
    EXPECT_FALSE(reloaded.has("server.port"));
}

TEST_F(ConfigFileTest, SuppliedDriverLoadsConfigRelativeToItsRoot) {
    std::ofstream(root / "config.json") << R"({"name":"custom"})";
    auto driver = std::make_shared<brazier::FileDriver>();
    driver->setRootPath(root.string());

    const brazier::ConfigManager config("config.json", driver);
    EXPECT_EQ(config.get("name", ""), "custom");
}

#ifdef _WIN32
TEST_F(ConfigFileTest, RootRelativeWindowsPathLoadsTheRequestedFile) {
    const auto path = root / "config.json";
    std::ofstream(path) << R"({"name":"root-relative"})";
    const auto rootRelative = path.root_directory() / path.relative_path();
    brazier::ConfigManager config(rootRelative.string());
    EXPECT_EQ(config.get("name", ""), "root-relative");
    config.set("name", "saved");
    config.save();
    brazier::ConfigManager reloaded(path.string());
    EXPECT_EQ(reloaded.get("name", ""), "saved");
}

TEST_F(ConfigFileTest, DriveRelativeWindowsPathKeepsItsDrive) {
    const auto path = root / "config.json";
    std::ofstream(path) << R"({"name":"drive-relative"})";
    const auto relative = std::filesystem::relative(path, std::filesystem::current_path());
    const std::string driveRelative = path.root_name().string() + relative.string();
    const brazier::ConfigManager config(driveRelative);
    EXPECT_EQ(config.get("name", ""), "drive-relative");
}
#endif

class ServerStorageTest : public TestBase {
protected:
    const std::filesystem::path root = createTempDir();

    void TearDown() override {
        std::filesystem::remove_all(root);
    }
};

TEST_F(ServerStorageTest, HttpServersKeepTheirDefaultDriversSeparate) {
    brazier::ConfigManager first("config_test.json");
    brazier::ConfigManager second("config_test.json");
    first.set("filesystem.drivers.local.root", (root / "one").string());
    second.set("filesystem.drivers.local.root", (root / "two").string());
    first.set<std::string>("filesystem.default", "local");
    second.set<std::string>("filesystem.default", "local");

    brazier::Server firstServer("127.0.0.1", 0, &first);
    brazier::Server secondServer("127.0.0.1", 0, &second);

    ASSERT_TRUE(firstServer.initialize());
    ASSERT_TRUE(secondServer.initialize());

    brazier::Filesystem firstFiles(firstServer.storage());
    brazier::Filesystem secondFiles(secondServer.storage());
    firstFiles.put("test.txt", "one");
    secondFiles.put("test.txt", "two");

    EXPECT_EQ(firstFiles.get("test.txt"), "one");
    EXPECT_EQ(secondFiles.get("test.txt"), "two");
}

TEST_F(ServerStorageTest, HttpsServersKeepTheirDefaultDriversSeparate) {
    brazier::ConfigManager first("config_test.json");
    brazier::ConfigManager second("config_test.json");
    first.set("filesystem.drivers.local.root", (root / "one").string());
    second.set("filesystem.drivers.local.root", (root / "two").string());

    brazier::HttpsServer firstServer("127.0.0.1", 0, &first);
    brazier::HttpsServer secondServer("127.0.0.1", 0, &second);

    ASSERT_TRUE(firstServer.initialize());
    ASSERT_TRUE(secondServer.initialize());

    brazier::Filesystem firstFiles(firstServer.storage());
    brazier::Filesystem secondFiles(secondServer.storage());
    firstFiles.put("test.txt", "one");
    secondFiles.put("test.txt", "two");

    EXPECT_EQ(firstFiles.get("test.txt"), "one");
    EXPECT_EQ(secondFiles.get("test.txt"), "two");
    EXPECT_NE(firstServer.storage().getDefaultDriver(), secondServer.storage().getDefaultDriver());
}
