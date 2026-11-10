// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <pgmspace.h>

namespace SmallTvGfx {
// The aggregate stays in flash. Indexing retains the upstream lookup semantics
// while using the ESP8266's aligned flash reader, including signed 16-bit values.
template <typename T, size_t N>
struct ProgmemTable {
    static_assert(sizeof(T) == 1 || sizeof(T) == 2, "Unsupported lookup element size");
    T values[N];
    T operator[](size_t index) const {
        return sizeof(T) == 1 ? static_cast<T>(pgm_read_byte(&values[index]))
                              : static_cast<T>(pgm_read_word(&values[index]));
    }
};
}
