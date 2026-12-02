/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include "BaseDriver.hpp"
#include <unordered_map>
#include <memory>
#include <mutex>
#include <vector>

namespace brazier {

    /** @brief A named driver registry belonging to one server or consumer. */
    class StorageManager {
    private:
        std::unordered_map<std::string, std::shared_ptr<BaseDriver>> drivers_;
        std::string defaultDriverName_;
        mutable std::mutex mutex_;

    public:
        /**
         * @brief Create an empty registry.
         */
        StorageManager() = default;

        /**
         * @brief Register a driver, replacing any existing driver with this name.
         * @param name Registry key.
         * @param driver Driver retained through shared ownership.
         */
        void registerDriver(const std::string& name, std::shared_ptr<BaseDriver> driver);

        /**
         * @brief Remove a named driver from this registry.
         * @param name Registry key to erase. An unknown name has no effect.
         */
        void unregisterDriver(const std::string& name);

        /**
         * @brief Select a registered driver as the default.
         * @param name Registry key.
         * @throws std::runtime_error If the name is not registered.
         */
        void setDefaultDriver(const std::string& name);

        /**
         * @brief Look up the default driver.
         * @return Shared ownership of the selected driver.
         * @throws std::runtime_error If the default driver is not registered.
         */
        std::shared_ptr<BaseDriver> getDefaultDriver() const;

        /**
         * @brief Look up a named driver.
         * @param name Registry key.
         * @return Shared ownership of the registered driver.
         * @throws std::runtime_error If the name is not registered.
         */
        std::shared_ptr<BaseDriver> getDriver(const std::string& name) const;

        /**
         * @brief Check whether a name is registered.
         * @param name Registry key.
         * @return True if the name exists.
         */
        bool hasDriver(const std::string& name) const;

        /**
         * @brief List registered names.
         * @return Driver names in unspecified order.
         */
        std::vector<std::string> getDriverNames() const;
    };
}
