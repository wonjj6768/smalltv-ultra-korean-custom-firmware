// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstddef>

// Emits leaf objects without allocating a whole KMA response. Braces in quoted
// strings do not alter nesting, and truncated documents are never accepted.
class KmaObjectStream {
   public:
    bool push(char c) {
        if (_ended && c != ' ' && c != '\r' && c != '\n' && c != '\t') _invalid = true;
        if (!_quoted && c == '{') {
            ++_depth;
            _started = true;
            _recording = true;
            _length = 0;
            _overflow = false;
        }
        if (_recording) {
            if (_length + 1 < sizeof(_object)) {
                _object[_length++] = c;
                _object[_length] = '\0';
            } else {
                _overflow = true;
            }
        }
        if (_quoted) {
            if (_escaped) _escaped = false;
            else if (c == '\\') _escaped = true;
            else if (c == '"') _quoted = false;
        } else if (c == '"') {
            _quoted = true;
        } else if (c == '}') {
            if (_depth <= 0) _invalid = true;
            else if (--_depth == 0) _ended = true;
            const bool ready = _recording && !_overflow;
            if (_overflow) _invalid = true;
            _recording = false;
            return ready;
        }
        return false;
    }
    const char* object() const { return _object; }
    bool complete() const { return _started && _ended && _depth == 0 && !_quoted && !_invalid; }

   private:
    char _object[320] = {};
    size_t _length = 0;
    int _depth = 0;
    bool _started = false;
    bool _ended = false;
    bool _recording = false;
    bool _quoted = false;
    bool _escaped = false;
    bool _overflow = false;
    bool _invalid = false;
};
