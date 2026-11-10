#pragma once
#include <cstdint>
#include <cstring>
#define PROGMEM
inline uint64_t gfxFlashReads = 0;
inline uint8_t gfxReadByte(const void* pointer) { ++gfxFlashReads; return *static_cast<const uint8_t*>(pointer); }
inline uint16_t gfxReadWord(const void* pointer) {
    ++gfxFlashReads; uint16_t value; std::memcpy(&value, pointer, sizeof(value)); return value;
}
#define pgm_read_byte(pointer) gfxReadByte(pointer)
#define pgm_read_word(pointer) gfxReadWord(pointer)
