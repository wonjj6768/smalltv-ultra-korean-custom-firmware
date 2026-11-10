#pragma once
#define FIRMWARE_HOST_TEST 1
#include "../../tools/host-exact/Arduino.h"
#include <functional>
#include <vector>
#include <limits>
constexpr size_t FLASH_SECTOR_SIZE = 4096;
struct EspClass {
    static inline std::vector<uint8_t> flash = std::vector<uint8_t>(4 * 1024 * 1024, 255);
    static inline size_t freeSketch = 0x80000, failReadAt = SIZE_MAX;
    static inline uint32_t readDelay = 0;
    static inline unsigned restarts = 0;
    static inline std::function<void()> onRead;
    static uint32_t getFreeSketchSpace() { return freeSketch; }
    static uint8_t getFlashChipMode() { return 2; }
    static bool flashRead(uint32_t offset, uint32_t* bytes, size_t length) {
        if (onRead) onRead();
        delay(readDelay);
        if (offset >= failReadAt || offset % 4 || length % 4 || offset + length > flash.size()) return false;
        std::memcpy(bytes, flash.data() + offset, length); return true;
    }
    static void restart() { ++restarts; }
};
inline EspClass ESP;
