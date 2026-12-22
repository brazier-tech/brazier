/**
* Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <chrono>

namespace brazier {

    /**
     * @brief Timeout configuration shared by TCP and TLS clients.
     *
     * All values represent the maximum duration of one logical operation.
     * The TLS handshake has its own deadline, separate from TCP connection
     * establishment.
     */
    struct Timeouts {
        /** @brief Maximum duration of DNS resolution and TCP connection establishment. */
        std::chrono::duration<std::uint64_t, std::milli> connect{5000};

        /** @brief Maximum duration of the TLS handshake. */
        std::chrono::duration<std::uint64_t, std::milli> handshake{5000};

        /** @brief Maximum duration of one send operation. */
        std::chrono::duration<std::uint64_t, std::milli> send{5000};

        /** @brief Maximum duration of one HTTP response read. */
        std::chrono::duration<std::uint64_t, std::milli> read{5000};
    };
}