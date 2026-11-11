// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace SystemHealth {
struct MemorySample {
    uint32_t freeHeap;
    uint32_t maxFreeBlock;
    uint32_t unusedStack;
};
MemorySample sampleMemory();
void loop();
void recordServiceMs(uint32_t duration);
uint64_t uptimeSeconds();
uint32_t minimumHeap();
uint32_t minimumBlock();
uint32_t minimumUnusedStack();
uint32_t longestServiceMs();
uint32_t bootId();
}  // namespace SystemHealth
