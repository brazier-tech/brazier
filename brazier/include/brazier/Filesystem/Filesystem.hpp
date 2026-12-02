/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include "BaseDriver.hpp"
#include "FileDriver.hpp"
#include "StorageManager.hpp"
#include <memory>
#include <optional>

namespace brazier {

    /**
     * @brief File operations through a selected storage driver.
     * Holds shared ownership of the driver, including after registry removal.
     * Paths are interpreted by the selected driver relative to its root.
     */
    class Filesystem {
    private:
        std::shared_ptr<BaseDriver> driver_;
        std::string driverName_;

    public:
        /**
         * @brief Select the default driver.
         * @param storage Registry to query.
         * @throws std::runtime_error If the default driver is missing or null.
         */
        explicit Filesystem(const StorageManager& storage);

        /**
         * @brief Select a named driver.
         * @param storage Registry to query.
         * @param name Registered driver name.
         * @throws std::runtime_error If the driver is missing or null.
         */
        Filesystem(const StorageManager& storage, const std::string& name);

        /**
         * @brief Use a driver directly.
         * @param driver Driver retained through shared ownership.
         * @throws std::runtime_error If the driver is null.
         */
        explicit Filesystem(std::shared_ptr<BaseDriver> driver);

        /**
         * @brief Get the name used to select the driver.
         * @return The selected name, or default/custom for those constructors.
         */
        std::string getDriverName() const;

        /**
         * @brief Get the driver implementation type.
         * @return Type reported by the driver.
         */
        std::string getDriverType() const;

        /**
         * @brief Access the selected driver.
         * @return Shared ownership of the driver.
         */
        std::shared_ptr<BaseDriver> getDriver() const;

        /**
         * @brief Read a file.
         * @param path File path.
         * @return File contents.
         * @throws std::exception Propagates errors reported by the driver.
         */
        std::string get(const std::string& path);

        /**
         * @brief Check whether a path exists.
         * @param path Path to inspect.
         * @return True if the path exists.
         * @throws std::exception Propagates errors reported by the driver.
         */
        bool exists(const std::string& path) const;

        /**
         * @brief Write a file, replacing its contents.
         * @param path File path.
         * @param content Contents to write.
         * @throws std::exception Propagates errors reported by the driver.
         */
        void put(const std::string& path, const std::string& content);

        /**
         * @brief Delete a file.
         * @param path File path.
         * @throws std::exception Propagates errors reported by the driver.
         */
        void deleteFile(const std::string& path);

        /**
         * @brief Copy a file.
         * @param source Source path.
         * @param destination Destination path.
         * @throws std::exception Propagates errors reported by the driver.
         */
        void copy(const std::string& source, const std::string& destination);

        /**
         * @brief Move a file.
         * @param source Source path.
         * @param destination Destination path.
         * @throws std::exception Propagates errors reported by the driver.
         */
        void move(const std::string& source, const std::string& destination);

        /**
         * @brief Run the driver coroutine to read a file.
         * @param path File path.
         * @return Awaitable containing file contents.
         * @throws std::exception Propagates errors reported by the driver.
         */
        boost::asio::awaitable<std::string> getAsync(const std::string& path);

        /**
         * @brief Run the driver coroutine to check whether a path exists.
         * @param path Path to inspect.
         * @return Awaitable containing true if the path exists.
         * @throws std::exception Propagates errors reported by the driver.
         */
        boost::asio::awaitable<bool> existsAsync(const std::string& path) const;

        /**
         * @brief Run the driver coroutine to write a file, replacing its contents.
         * @param path File path.
         * @param content Contents to write.
         * @return Awaitable completed when the operation finishes.
         * @throws std::exception Propagates errors reported by the driver.
         */
        boost::asio::awaitable<void> putAsync(const std::string& path, const std::string& content);

        /**
         * @brief Run the driver coroutine to delete a file.
         * @param path File path.
         * @return Awaitable completed when the operation finishes.
         * @throws std::exception Propagates errors reported by the driver.
         */
        boost::asio::awaitable<void> deleteFileAsync(const std::string& path);

        /**
         * @brief Run the driver coroutine to copy a file.
         * @param source Source path.
         * @param destination Destination path.
         * @return Awaitable completed when the operation finishes.
         * @throws std::exception Propagates errors reported by the driver.
         */
        boost::asio::awaitable<void> copyAsync(const std::string& source, const std::string& destination);

        /**
         * @brief Run the driver coroutine to move a file.
         * @param source Source path.
         * @param destination Destination path.
         * @return Awaitable completed when the operation finishes.
         * @throws std::exception Propagates errors reported by the driver.
         */
        boost::asio::awaitable<void> moveAsync(const std::string& source, const std::string& destination);
    };
}
