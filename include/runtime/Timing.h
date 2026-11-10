// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>

namespace Timing {
// Deadlines must be less than 2^31 ms ahead. Works across millis() rollover.
inline bool due(uint32_t now, uint32_t deadline) {
    return static_cast<int32_t>(now - deadline) >= 0;
}
inline uint32_t elapsed(uint32_t now, uint32_t start) { return now - start; }
}  // namespace Timing
