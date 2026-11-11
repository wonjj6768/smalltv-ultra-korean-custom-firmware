// SPDX-License-Identifier: GPL-3.0-or-later
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <Logger.h>
#include <algorithm>
#include <user_interface.h>
#include "runtime/SystemHealth.h"
#include "runtime/Uptime.h"

namespace SystemHealth {
static UptimeCounter uptime;
static uint32_t lastSample = 0;
static uint32_t minHeap = UINT32_MAX;
static uint32_t minBlock = UINT32_MAX;
static uint32_t minUnusedStack = UINT32_MAX;
static uint32_t maxService = 0;
static uint32_t lastWarning = 0;
static bool warned = false;

MemorySample sampleMemory() {
    const MemorySample sample{ESP.getFreeHeap(), ESP.getMaxFreeBlockSize(), ESP.getFreeContStack()};
    minHeap = std::min(minHeap, sample.freeHeap);
    minBlock = std::min(minBlock, sample.maxFreeBlock);
    // The SDK's painted continuation stack estimates unused space; never repaint it.
    minUnusedStack = std::min(minUnusedStack, sample.unusedStack);
    return sample;
}

void loop() {
    const uint32_t now = millis();
    uptime.tick(now);
    if (minHeap != UINT32_MAX && Timing::elapsed(now, lastSample) < 1000) return;
    lastSample = now;
    const auto memory = sampleMemory();
    if (memory.freeHeap < 6000 && (!warned || Timing::elapsed(now, lastWarning) >= 300000)) {
        warned = true;
        lastWarning = now;
        Logger::warn("Low heap; weather requests will wait for memory", "SystemHealth");
    }
}
void recordServiceMs(uint32_t duration) { maxService = std::max(maxService, duration); }
uint64_t uptimeSeconds() { return uptime.seconds(millis()); }
uint32_t minimumHeap() { return minHeap; }
uint32_t minimumBlock() { return minBlock; }
uint32_t minimumUnusedStack() { return minUnusedStack; }
uint32_t longestServiceMs() { return maxService; }
uint32_t bootId() { static const uint32_t id = os_random() | 1U; return id; }
}  // namespace SystemHealth
