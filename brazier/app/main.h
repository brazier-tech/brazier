/**
 * Copyright (c) 2026 Kirill Sergeev, Nikolay Sugonyako, Andrey Agarkov, Hlib Safiannikov.
 * SPDX-License-Identifier: LGPL-3.0-or-later
 *
 * This source code is licensed under the LGPL license found in the
 * LICENSE file in the root directory of this source tree.
 */

#pragma once

#include <brazier/vendor/ConfigManager.hpp>

namespace app {
    /** @brief Configuration shared by the demo servers. */
    inline const brazier::ConfigManager& configuration() {
        static const brazier::ConfigManager CONF{"config_test.json"};
        return CONF;
    }
}
