// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

namespace Crc32 {
// CRC-32/MPEG-2 (the ESP8266 Arduino eboot/elf2bin convention).
inline uint32_t updateByte(uint32_t crc, uint8_t value) {
    static constexpr uint32_t table[16] = {
        0x00000000,0x04c11db7,0x09823b6e,0x0d4326d9,
        0x130476dc,0x17c56b6b,0x1a864db2,0x1e475005,
        0x2608edb8,0x22c9f00f,0x2f8ad6d6,0x2b4bcb61,
        0x350c9b64,0x31cd86d3,0x3c8ea00a,0x384fbdbd};
    crc = (crc << 4) ^ table[(crc >> 28) ^ (value >> 4)];
    return (crc << 4) ^ table[(crc >> 28) ^ (value & 15)];
}
}  // namespace Crc32
