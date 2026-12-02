/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#include "../../include/brazier/Filesystem/StorageManager.hpp"

using namespace brazier;

void StorageManager::registerDriver(const std::string& name, std::shared_ptr<BaseDriver> driver) {
	std::lock_guard<std::mutex> lock(mutex_);
	drivers_[name] = driver;
}

void StorageManager::unregisterDriver(const std::string& name) {
	std::lock_guard<std::mutex> lock(mutex_);
	drivers_.erase(name);
}

void StorageManager::setDefaultDriver(const std::string& name) {
	std::lock_guard<std::mutex> lock(mutex_);
	if (drivers_.find(name) == drivers_.end()) {
		throw std::runtime_error("Driver not found: " + name);
	}
	defaultDriverName_ = name;
}

std::shared_ptr<BaseDriver> StorageManager::getDefaultDriver() const {
	std::lock_guard<std::mutex> lock(mutex_);
	auto it = drivers_.find(defaultDriverName_);

	if (it == drivers_.end())
		throw std::runtime_error("Driver not found: " + defaultDriverName_);

	return it->second;
}

std::shared_ptr<BaseDriver> StorageManager::getDriver(const std::string& name) const {
	std::lock_guard<std::mutex> lock(mutex_);
	if (drivers_.find(name) == drivers_.end()) {
		throw std::runtime_error("Driver not found: " + name);
	}

	return drivers_.at(name);
}

bool StorageManager::hasDriver(const std::string& name) const {
	std::lock_guard<std::mutex> lock(mutex_);
	return drivers_.find(name) != drivers_.end();
}

std::vector<std::string> StorageManager::getDriverNames() const {
	std::lock_guard<std::mutex> lock(mutex_);
	std::vector<std::string> names;

	for (const auto& pair : drivers_) {
		names.push_back(pair.first);
	}
	return names;
}
