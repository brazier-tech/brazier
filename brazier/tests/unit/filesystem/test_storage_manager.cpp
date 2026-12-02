/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>
#include <algorithm>
#include "../../../include/brazier/Filesystem/StorageManager.hpp"
#include "../../../include/brazier/Filesystem/FileDriver.hpp"

class StorageManagerTest : public ::testing::Test {
protected:
    brazier::StorageManager mgr;
};

TEST_F(StorageManagerTest, RegisterAndGetDriver) {
    auto driver = std::make_shared<brazier::FileDriver>();
    const std::string name = "test_driver";
    mgr.registerDriver(name, driver);
    auto retrieved = mgr.getDriver(name);
    EXPECT_EQ(retrieved, driver);
    EXPECT_TRUE(mgr.hasDriver(name));
}

TEST_F(StorageManagerTest, GetNonExistentThrows) {
    EXPECT_THROW(mgr.getDriver("non_existent"), std::runtime_error);
}

TEST_F(StorageManagerTest, UnregisterDriver) {
    auto driver = std::make_shared<brazier::FileDriver>();
    const std::string name = "to_unregister";
    mgr.registerDriver(name, driver);
    EXPECT_TRUE(mgr.hasDriver(name));
    mgr.unregisterDriver(name);
    EXPECT_FALSE(mgr.hasDriver(name));
    EXPECT_THROW(mgr.getDriver(name), std::runtime_error);
}

TEST_F(StorageManagerTest, SetDefaultDriver) {
    auto driver = std::make_shared<brazier::FileDriver>();
    const std::string name = "default_driver";
    mgr.registerDriver(name, driver);
    mgr.setDefaultDriver(name);
    auto defaultDriver = mgr.getDefaultDriver();
    EXPECT_EQ(defaultDriver, driver);
}

TEST_F(StorageManagerTest, SetDefaultNonExistentThrows) {
    EXPECT_THROW(mgr.setDefaultDriver("missing"), std::runtime_error);
}

TEST_F(StorageManagerTest, GetDefaultWhenNotSetThrows) {
    for (const auto& name : mgr.getDriverNames()) {
        mgr.unregisterDriver(name);
    }
    EXPECT_THROW(mgr.getDefaultDriver(), std::runtime_error);
}

TEST_F(StorageManagerTest, GetDriverNames) {
    auto d1 = std::make_shared<brazier::FileDriver>();
    auto d2 = std::make_shared<brazier::FileDriver>();
    mgr.registerDriver("one", d1);
    mgr.registerDriver("two", d2);
    auto names = mgr.getDriverNames();
    EXPECT_EQ(names.size(), 2);
    EXPECT_TRUE(std::find(names.begin(), names.end(), "one") != names.end());
    EXPECT_TRUE(std::find(names.begin(), names.end(), "two") != names.end());
}

TEST_F(StorageManagerTest, RegisterOverwritesExisting) {
    auto d1 = std::make_shared<brazier::FileDriver>();
    auto d2 = std::make_shared<brazier::FileDriver>();
    mgr.registerDriver("same", d1);
    mgr.registerDriver("same", d2);
    auto retrieved = mgr.getDriver("same");
    EXPECT_EQ(retrieved, d2);
}

TEST_F(StorageManagerTest, UnregisterNonExistentDoesNothing) {
    EXPECT_FALSE(mgr.hasDriver("missing"));
    EXPECT_NO_THROW(mgr.unregisterDriver("missing"));
    EXPECT_FALSE(mgr.hasDriver("missing"));
}
TEST_F(StorageManagerTest, UnregisteringADriverDoesNotAffectAnotherRegistry) {
    brazier::StorageManager other;
    auto first = std::make_shared<brazier::FileDriver>();
    auto second = std::make_shared<brazier::FileDriver>();
    mgr.registerDriver("local", first);
    other.registerDriver("local", second);
    mgr.setDefaultDriver("local");
    other.setDefaultDriver("local");

    EXPECT_EQ(mgr.getDefaultDriver(), first);
    EXPECT_EQ(other.getDefaultDriver(), second);
    mgr.unregisterDriver("local");
    EXPECT_FALSE(mgr.hasDriver("local"));
    EXPECT_EQ(other.getDriver("local"), second);
    EXPECT_EQ(other.getDefaultDriver(), second);
}
