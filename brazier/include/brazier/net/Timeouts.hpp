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
        std::chrono::milliseconds connect{5000};

        /** @brief Maximum duration of the TLS handshake. */
        std::chrono::milliseconds handshake{5000};

        /** @brief Maximum duration of one write operation. */
        std::chrono::milliseconds write{5000};

        /** @brief Maximum duration of one HTTP response read. */
        std::chrono::milliseconds read{5000};
    };
}