// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstring>

// ESP8266WebServer sends each sendContent() call as a separate HTTP chunk.
// Keep bounded stack storage while combining small JSON fields and characters.
template <typename Sink>
class BufferedJsonWriter {
   public:
    explicit BufferedJsonWriter(Sink& sink) : _sink(sink) {}
    BufferedJsonWriter(const BufferedJsonWriter&) = delete;
    BufferedJsonWriter& operator=(const BufferedJsonWriter&) = delete;

    void append(const char* value) { append(value, std::strlen(value)); }

    void append(const char* value, size_t length) {
        while (length != 0) {
            const size_t room = CAPACITY - _used;
            const size_t count = length < room ? length : room;
            std::memcpy(_buffer + _used, value, count);
            _used += count;
            value += count;
            length -= count;
            if (_used == CAPACITY) flush();
        }
    }

    void quoted(const char* value, size_t length) {
        append("\"");
        static constexpr char hexDigits[] = "0123456789abcdef";
        for (size_t i = 0; i < length; ++i) {
            const auto c = static_cast<uint8_t>(value[i]);
            switch (c) {
                case '"': append("\\\""); break;
                case '\\': append("\\\\"); break;
                case '\b': append("\\b"); break;
                case '\f': append("\\f"); break;
                case '\n': append("\\n"); break;
                case '\r': append("\\r"); break;
                case '\t': append("\\t"); break;
                default:
                    if (c < 0x20) {
                        const char escaped[] = {'\\', 'u', '0', '0', hexDigits[c >> 4], hexDigits[c & 0xf]};
                        append(escaped, sizeof(escaped));
                    } else {
                        append(value + i, 1); // Retain UTF-8 bytes unchanged.
                    }
            }
        }
        append("\"");
    }

    void number(float value, uint8_t decimals = 1) {
        if (!std::isfinite(value) || decimals > 6) {
            append("null");
            return;
        }
        char buffer[32];
        const int length = std::snprintf(buffer, sizeof(buffer), "%.*f", decimals, static_cast<double>(value));
        if (length < 0 || static_cast<size_t>(length) >= sizeof(buffer)) {
            append("null");
            return;
        }
        append(buffer, static_cast<size_t>(length));
    }

    // Call before chunkedResponseFinalize(); an empty flush must not terminate
    // the HTTP response early by sending a zero-length data chunk.
    void flush() {
        if (_used == 0) return;
        _sink.sendContent(_buffer, _used);
        _used = 0;
    }

   private:
    static constexpr size_t CAPACITY = 256;
    Sink& _sink;
    char _buffer[CAPACITY];
    size_t _used = 0;
};
