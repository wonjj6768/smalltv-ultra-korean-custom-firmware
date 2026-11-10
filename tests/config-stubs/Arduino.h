#pragma once
#define FIRMWARE_HOST_TEST 1
#include "../../tools/host-exact/Arduino.h"
#include <array>
#include <climits>
#include <cstring>
static constexpr size_t FLASH_SECTOR_SIZE = 4096;
struct EspClass {
    static inline std::array<uint8_t, 16384> flash = [] { std::array<uint8_t,16384> data{}; data.fill(255); return data; }();
    static inline int mutationBudget = INT_MAX;
    static inline unsigned mutations = 0;
    static uint32_t getFlashChipRealSize() { return flash.size(); }
    static bool flashRead(uint32_t offset, uint32_t* data, size_t length) {
        if (offset + length > flash.size() || offset % 4 || length % 4) return false;
        std::memcpy(data, flash.data() + offset, length); return true;
    }
    static bool flashEraseSector(uint32_t sector) {
        if (sector >= 4 || mutationBudget-- <= 0) return false;
        ++mutations; std::fill_n(flash.begin() + sector * 4096, 4096, 255); return true;
    }
    static bool flashWrite(uint32_t offset, const uint32_t* data, size_t length) {
        if (offset + length > flash.size() || offset % 4 || length % 4) return false;
        const auto* bytes = reinterpret_cast<const uint8_t*>(data);
        for (size_t i = 0; i < length; i += 4) {
            if (mutationBudget-- <= 0) return false;
            ++mutations;
            for (size_t j = 0; j < 4; ++j) {
                if ((flash[offset+i+j] & bytes[i+j]) != bytes[i+j]) return false;
                flash[offset+i+j] &= bytes[i+j];
            }
        }
        return true;
    }
};
inline EspClass ESP;
