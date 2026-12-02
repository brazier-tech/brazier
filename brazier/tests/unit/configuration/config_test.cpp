/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include <gtest/gtest.h>
#include <string>
#include "../../../include/brazier/Core"

TEST(ConfigTest, LoadConfig) {
	brazier::ConfigManager config("config_test.json");
	EXPECT_TRUE(config.has("app_name"));
}

TEST(ConfigTest, GetConfigValue) {
	brazier::ConfigManager config("config_test.json");
	std::string value = config.get("app_name", "default_app");
	EXPECT_EQ(value, "brazierApp");
}

TEST(ConfigTest, SetConfigValue) {
	brazier::ConfigManager config("config_test.json");
	config.set<std::string>("app_name", "NewLightApp");

	std::string value = config.get("app_name", "default_app");

	EXPECT_EQ(value, "NewLightApp");
}

TEST(ConfigTest, RemoveConfigValue) {
	brazier::ConfigManager config("config_test.json");
	config.remove("app_name");
	std::string value = config.get("app_name", "default_app");

	EXPECT_EQ(value, "default_app");
}

TEST(ConfigTest, HasConfigValue) {
	brazier::ConfigManager config("config_test.json");
	config.remove("app_name");
	bool has_value = config.has("app_name");

	EXPECT_FALSE(has_value);
}

TEST(ConfigTest, GetKeysWithPrefix) {
	brazier::ConfigManager config("config_test.json");
	config.set("server.host", "0.0.0.0");
	config.set<int>("server.port", 3502);
	nlohmann::json keys = config.getNestedJson("server");

	EXPECT_EQ(keys["host"], "0.0.0.0");
	EXPECT_EQ(keys["port"], 3502);
}

TEST(ConfigTest, ClearConfig) {
	brazier::ConfigManager config("config_test.json");
	config.clear();
	std::string value = config.get("app_name", "default_app");

	EXPECT_EQ(value, "default_app");
}

TEST(ConfigTest, ReloadConfig) {
	brazier::ConfigManager config("config_test.json");
	config.set<std::string>("app_name", "TempApp");
	config.reload();
	std::string value = config.get("app_name", "default_app");

	EXPECT_EQ(value, "brazierApp");
}
