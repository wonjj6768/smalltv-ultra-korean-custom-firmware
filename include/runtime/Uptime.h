// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>
#include "runtime/Timing.h"

class UptimeCounter {
   public:
    void tick(uint32_t now) { _totalMs += Timing::elapsed(now, _lastMs); _lastMs = now; }
    uint64_t seconds(uint32_t now) const { return (_totalMs + Timing::elapsed(now, _lastMs)) / 1000; }
   private:
    uint32_t _lastMs = 0;
    uint64_t _totalMs = 0;
};
