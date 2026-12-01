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