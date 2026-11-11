#pragma once
#define FIRMWARE_HOST_TEST 1
#include "../../../tools/host-exact/Arduino.h"
#include <ctime>
#include <functional>

struct EspClass {
    static inline uint32_t heap = 24000;
    static inline uint32_t block = 18000;
    static inline uint32_t stack = 4096;
    static uint32_t getFreeHeap() { return heap; }
    static uint32_t getMaxFreeBlockSize() { return block; }
    static uint32_t getFreeContStack() { return stack; }
};
inline EspClass ESP;
inline std::function<void(bool)> timeCallback;
inline uint32_t configTimeCalls = 0;
inline void configTime(long, int, const char*, const char*, const char*) { ++configTimeCalls; }
