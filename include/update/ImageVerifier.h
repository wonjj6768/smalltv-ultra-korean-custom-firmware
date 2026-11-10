// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include "runtime/Crc32.h"

namespace FirmwareUpdate {
enum class Kind : uint8_t { Firmware, FilesystemGzip };
enum class ImageError : uint8_t { None, Format, Length, Checksum };

// Arduino ESP8266 elf2bin/eboot CRC: non-reflected 0x04c11db7, initial all ones.
inline uint32_t crc8266Byte(uint32_t crc, uint8_t value) {
    return Crc32::updateByte(crc, value);
}

class ImageVerifier {
   public:
    static constexpr size_t CRC_SIZE_OFFSET = 4112;
    static constexpr size_t CRC_VALUE_OFFSET = 4116;
    void reset(Kind kind, size_t capacity, size_t expectedSize, uint32_t filesystemSize, const char* requiredMarker = nullptr) {
        _kind = kind; _capacity = capacity; _expectedSize = expectedSize;
        _filesystemSize = filesystemSize; _count = 0; _crc = UINT32_MAX;
        _sizeField = 0; _crcField = 0; _tail = {}; _error = ImageError::None;
        _marker = requiredMarker; _markerLength = _match = 0; _markerFound = !requiredMarker;
        _prefix = {};
        if (_marker) {
            while (_marker[_markerLength] && _markerLength < _prefix.size()) ++_markerLength;
            if (!_markerLength || _marker[_markerLength]) { _error = ImageError::Format; return; }
            for (uint8_t i = 1, matched = 0; i < _markerLength; ++i) {
                while (matched && _marker[i] != _marker[matched]) matched = _prefix[matched - 1];
                if (_marker[i] == _marker[matched]) ++matched;
                _prefix[i] = matched;
            }
        }
    }
    bool add(const uint8_t* data, size_t length) {
        if (_error != ImageError::None) return false;
        if (length > _capacity - _count || (_expectedSize && length > _expectedSize - _count)) {
            _error = ImageError::Length; return false;
        }
        for (size_t i = 0; i < length; ++i) {
            const uint8_t value = data[i];
            const size_t offset = _count++;
            _tail[offset % _tail.size()] = value;
            if (_kind == Kind::Firmware) {
                if (!_markerFound && _marker) {
                    while (_match && value != static_cast<uint8_t>(_marker[_match])) _match = _prefix[_match - 1];
                    if (value == static_cast<uint8_t>(_marker[_match])) ++_match;
                    if (_match == _markerLength) _markerFound = true;
                }
                if ((offset == 0 || offset == 4096) && value != 0xe9) _error = ImageError::Format;
                if ((offset == 1 || offset == 4097) && (value == 0 || value > 16)) _error = ImageError::Format;
                if (offset >= CRC_SIZE_OFFSET && offset < CRC_VALUE_OFFSET)
                    _sizeField |= static_cast<uint32_t>(value) << ((offset - CRC_SIZE_OFFSET) * 8);
                if (offset >= CRC_VALUE_OFFSET && offset < CRC_VALUE_OFFSET + 4)
                    _crcField |= static_cast<uint32_t>(value) << ((offset - CRC_VALUE_OFFSET) * 8);
                _crc = crc8266Byte(_crc, offset >= CRC_SIZE_OFFSET && offset < CRC_VALUE_OFFSET + 4 ? 0 : value);
                if (offset == CRC_VALUE_OFFSET + 3 &&
                    (_sizeField < 4128 || _sizeField > _capacity || (_expectedSize && _sizeField != _expectedSize)))
                    _error = ImageError::Length;
            } else {
                if ((offset == 0 && value != 0x1f) || (offset == 1 && value != 0x8b) ||
                    (offset == 2 && value != 8) || (offset == 3 && (value & 0xe0)))
                    _error = ImageError::Format;
            }
            if (_error != ImageError::None) return false;
        }
        return true;
    }
    ImageError finish() const {
        if (_error != ImageError::None) return _error;
        if (!_count || (_expectedSize && _count != _expectedSize)) return ImageError::Length;
        if (_kind == Kind::Firmware) {
            if (!_markerFound) return ImageError::Format;
            if (_count < 4128 || _count != _sizeField) return ImageError::Length;
            return _crc == _crcField ? ImageError::None : ImageError::Checksum;
        }
        if (_count < 18) return ImageError::Length;
        uint32_t expanded = 0;
        for (size_t i = 0; i < 4; ++i)
            expanded |= static_cast<uint32_t>(_tail[(_count - 4 + i) % _tail.size()]) << (8 * i);
        return expanded == _filesystemSize ? ImageError::None : ImageError::Length;
    }
    ImageError error() const { return _error; }
   private:
    Kind _kind = Kind::Firmware;
    size_t _capacity = 0, _expectedSize = 0, _count = 0;
    uint32_t _filesystemSize = 0, _crc = UINT32_MAX, _sizeField = 0, _crcField = 0;
    std::array<uint8_t, 8> _tail{};
    ImageError _error = ImageError::None;
    const char* _marker = nullptr;
    std::array<uint8_t, 32> _prefix{};
    uint8_t _markerLength = 0, _match = 0;
    bool _markerFound = true;
};
}  // namespace FirmwareUpdate
