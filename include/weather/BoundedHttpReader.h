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
    static constexpr uint32_t TOTAL_TIMEOUT_MS = 20000;
    static constexpr uint32_t IDLE_TIMEOUT_MS = 3000;
    static constexpr uint32_t HEADER_TIMEOUT_MS = 10000;
    static constexpr size_t MAX_BODY_BYTES = 65536;
    enum class Error : uint8_t { None, Headers, Status, Length, Encoding, TotalTimeout, IdleTimeout, Truncated, BodyLimit };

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
        if (_statusCode != 200) return fail(Error::Status);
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
                    return fail(Error::Length);
                }
                _contentLength = static_cast<int>(length);
            } else if (strncmp(line, "transfer-encoding:", 18) == 0 ||
                       strncmp(line, "content-encoding:", 17) == 0) {
                // Requests use HTTP/1.0 + identity. Never parse chunks/compressed bytes as JSON.
                const char* value = strchr(line, ':') + 1;
                while (*value == ' ' || *value == '\t') ++value;
                if (strcmp(value, "identity") != 0) return fail(Error::Encoding);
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
                fail(Error::Truncated);
            }
            return -1;
        }
        if (++_bodyBytes > MAX_BODY_BYTES) {
            fail(Error::BodyLimit);
            return -1;
        }
        return value;
    }

    bool complete() const {
        return !_failed && _headersRead &&
               (_contentLength >= 0 ? _bodyBytes == static_cast<size_t>(_contentLength) : _eof);
    }
    uint16_t statusCode() const { return _statusCode; }
    size_t bodyBytes() const { return _bodyBytes; }
    uint32_t elapsedMs() const { return Timing::elapsed(millis(), _started); }
    Error error() const { return _error; }
    const char* errorName() const {
        switch (_error) {
            case Error::None: return "none";
            case Error::Headers: return "header";
            case Error::Status: return "http-status";
            case Error::Length: return "length";
            case Error::Encoding: return "encoding";
            case Error::TotalTimeout: return "total-timeout";
            case Error::IdleTimeout: return "idle-timeout";
            case Error::Truncated: return "truncated";
            case Error::BodyLimit: return "body-limit";
        }
        return "unknown";
    }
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
    bool fail(Error error = Error::Headers) {
        if (!_failed) _error = error;
        _failed = true;
        return false;
    }
    int readRaw() {
        while (!_failed) {
            const uint32_t now = millis();
            if (Timing::elapsed(now, _started) >= TOTAL_TIMEOUT_MS) {
                fail(Error::TotalTimeout);
                return -1;
            }
            if (Timing::elapsed(now, _lastData) >= (_headersRead ? IDLE_TIMEOUT_MS : HEADER_TIMEOUT_MS)) {
                fail(Error::IdleTimeout);
                return -1;
            }
            if (_service != nullptr) _service();
            if (_client.available()) {
                const int value = _client.read();
                if (value >= 0) { _lastData = millis(); return value; }
            }
            // available() may yield after seeing an empty buffer. A final
            // packet plus FIN can arrive in that yield; drain those bytes
            // even when connected() now reports a closed socket.
            if (!_client.connected() && !_client.available()) return -1;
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
    Error _error = Error::None;
};
