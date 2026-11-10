// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <Arduino.h>
#include <Client.h>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include "runtime/Timing.h"

// Fixed memory, absolute deadline as well as idle timeout. A trickling response
// must not keep the main loop captive simply by supplying one byte at a time.
class BoundedHttpReader {
   public:
    static constexpr uint32_t TOTAL_TIMEOUT_MS = 12000;
    static constexpr uint32_t IDLE_TIMEOUT_MS = 1500;
    static constexpr size_t MAX_BODY_BYTES = 65536;

    BoundedHttpReader(Client& client, void (*service)())
        : _client(client), _service(service), _started(millis()), _lastData(_started) {}

    bool begin() {
        char line[192];
        if (!readLine(line, sizeof(line))) return fail();
        const size_t length = strlen(line);
        if (length >= 12 &&
            (strncmp(line, "HTTP/1.0 ", 9) == 0 || strncmp(line, "HTTP/1.1 ", 9) == 0) &&
            isdigit(static_cast<unsigned char>(line[9])) && isdigit(static_cast<unsigned char>(line[10])) &&
            isdigit(static_cast<unsigned char>(line[11])) && (length == 12 || line[12] == ' ')) {
            _statusCode = (line[9] - '0') * 100 + (line[10] - '0') * 10 + line[11] - '0';
        }
        if (_statusCode != 200) return fail();
        while (readLine(line, sizeof(line))) {
            if (line[0] == '\0') {
                _headersRead = true;
                return true;
            }
            for (char* c = line; *c != '\0'; ++c) {
                *c = static_cast<char>(tolower(static_cast<unsigned char>(*c)));
            }
            if (strncmp(line, "content-length:", 15) == 0) {
                char* end = nullptr;
                const char* value = line + 15;
                while (*value == ' ' || *value == '\t') ++value;
                const unsigned long length = strtoul(value, &end, 10);
                while (end != nullptr && (*end == ' ' || *end == '\t')) ++end;
                if (*value == '-' || end == value || *end != '\0' || length > MAX_BODY_BYTES ||
                    (_contentLength >= 0 && _contentLength != static_cast<int>(length))) {
                    return fail();
                }
                _contentLength = static_cast<int>(length);
            } else if (strncmp(line, "transfer-encoding:", 18) == 0 ||
                       strncmp(line, "content-encoding:", 17) == 0) {
                // Requests use HTTP/1.0 + identity. Never parse chunks/compressed bytes as JSON.
                const char* value = strchr(line, ':') + 1;
                while (*value == ' ' || *value == '\t') ++value;
                if (strcmp(value, "identity") != 0) return fail();
            }
        }
        return fail();
    }

    int read() {
        if (_failed || !_headersRead) return -1;
        if (_contentLength >= 0 && _bodyBytes == static_cast<size_t>(_contentLength)) return -1;
        const int value = readRaw();
        if (value < 0) {
            if (!_failed && (_contentLength < 0 || _bodyBytes == static_cast<size_t>(_contentLength))) {
                _eof = true;
            } else {
                fail();
            }
            return -1;
        }
        if (++_bodyBytes > MAX_BODY_BYTES) {
            fail();
            return -1;
        }
        return value;
    }

    bool complete() const {
        return !_failed && _headersRead &&
               (_contentLength >= 0 ? _bodyBytes == static_cast<size_t>(_contentLength) : _eof);
    }
    uint16_t statusCode() const { return _statusCode; }
    size_t readBytes(char* buffer, size_t capacity) {
        size_t count = 0;
        while (count < capacity) {
            const int value = read();
            if (value < 0) break;
            buffer[count++] = static_cast<char>(value);
        }
        return count;
    }

   private:
    bool fail() { _failed = true; return false; }
    int readRaw() {
        while (!_failed) {
            const uint32_t now = millis();
            if (Timing::elapsed(now, _started) >= TOTAL_TIMEOUT_MS ||
                Timing::elapsed(now, _lastData) >= IDLE_TIMEOUT_MS) {
                fail();
                return -1;
            }
            if (_service != nullptr) _service();
            if (_client.available()) {
                const int value = _client.read();
                if (value >= 0) { _lastData = millis(); return value; }
            }
            if (!_client.connected()) return -1;
            delay(1);
        }
        return -1;
    }
    bool readLine(char* line, size_t capacity) {
        size_t length = 0;
        int value;
        while ((value = readRaw()) >= 0) {
            if (++_headerBytes > 4096) return fail();
            if (value == '\n') { line[length] = '\0'; return true; }
            if (value == '\r') continue;
            if (length + 1 >= capacity) return fail();
            line[length++] = static_cast<char>(value);
        }
        return fail();
    }

    Client& _client;
    void (*_service)();
    uint32_t _started;
    uint32_t _lastData;
    size_t _headerBytes = 0;
    size_t _bodyBytes = 0;
    int _contentLength = -1;
    uint16_t _statusCode = 0;
    bool _headersRead = false;
    bool _failed = false;
    bool _eof = false;
};
