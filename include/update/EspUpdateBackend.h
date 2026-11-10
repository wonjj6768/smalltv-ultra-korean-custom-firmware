// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <Arduino.h>
#include <ESP8266WiFi.h>
#include <Updater.h>
#include <eboot_command.h>
#include <flash_hal.h>
#include "update/OtaSession.h"

namespace FirmwareUpdate {
inline size_t stagingCapacity() {
    const uint32_t available = ESP.getFreeSketchSpace();
    return available > 4096 ? (available - 4096) & ~4095UL : 0;
}

class EspUpdateBackend : public Backend {
   public:
    bool begin(size_t capacity, Kind kind, const char* md5) override {
        _message = "";
        if (Update.isRunning()) { _message = F("Another update owns flash"); return false; }
#if !defined(ATOMIC_FS_UPDATE)
        if (kind == Kind::FilesystemGzip) { _message = F("Atomic filesystem support unavailable"); return false; }
#endif
        _previousSleep = WiFi.getSleepMode();
        _powerChanged = true;
        _kind = kind; _bytes = 0; _crc = UINT32_MAX; _readbackOk = false;
        _stagingAddress = FS_PHYS_ADDR - ((capacity + 4095) & ~size_t(4095));
        Update.onEnd([this]() { if (_committing) verifyStagedImage(); });
        if (!Update.begin(capacity, kind == Kind::Firmware ? U_FLASH : U_FS)) {
            _message = Update.getErrorString(); restorePower(); return false;
        }
        if (md5 && !Update.setMD5(md5)) { _message = F("Invalid MD5"); abort(); return false; }
        return true;
    }
    size_t write(const uint8_t* data, size_t length) override {
        const size_t result = Update.write(const_cast<uint8_t*>(data), length);
        if (result != length) _message = Update.getErrorString();
        else {
            if (_bytes <= 2 && _bytes + length > 2) _originalMode = data[2 - _bytes];
            for (size_t i = 0; i < length; ++i) _crc = Crc32::updateByte(_crc, data[i]);
            _bytes += length;
        }
        return result;
    }
    bool commit() override {
        // OtaSession already checked exact image length, CRC/type and request END.
        // Capacity includes a deliberately unused byte, allowing abort() below
        // to call end(false) without ever committing a complete cancelled file.
        _committing = true;
        const bool ended = Update.end(true);
        _committing = false;
        const bool ok = ended && _readbackOk;
        if (!ended) _message = Update.getErrorString();
        restorePower();
        return ok;
    }
    void abort() override {
        if (Update.isRunning()) Update.end(false);
        restorePower();
    }
    const String& message() const { return _message; }
    bool committing() const { return _committing; }
   private:
    void verifyStagedImage() {
        eboot_command command{};
        const bool queued = eboot_command_read(&command) == 0;
        // Remove the copy command before any read/yield. A reset during this
        // verification keeps the current firmware/filesystem. Queue it again
        // only when the actual flash bytes match the accepted input.
        eboot_command_clear();
        if (!queued || command.action != ACTION_COPY_RAW || command.args[0] != _stagingAddress ||
            command.args[1] != (_kind == Kind::Firmware ? 0U : FS_PHYS_ADDR) || command.args[2] != _bytes || !_bytes) {
            _message = F("Invalid staged flash copy command"); return;
        }
        alignas(4) std::array<uint8_t, 256> buffer{};
        uint32_t crc = UINT32_MAX;
        const uint32_t started = millis();
        for (size_t offset = 0; offset < _bytes; offset += buffer.size()) {
            const size_t count = std::min(buffer.size(), _bytes - offset);
            if (Timing::elapsed(millis(), started) >= 15000 ||
                !ESP.flashRead(_stagingAddress + offset, reinterpret_cast<uint32_t*>(buffer.data()), (count + 3) & ~size_t(3))) {
                _message = F("Staged flash read failed or timed out; installation was not queued"); return;
            }
            if (offset == 0 && _kind == Kind::Firmware && buffer[2] != _originalMode) {
                // The SDK can adapt only byte 2 to the device's flash mode.
                if (buffer[2] != static_cast<uint8_t>(ESP.getFlashChipMode())) {
                    _message = F("Staged flash mode mismatch"); return;
                }
                buffer[2] = _originalMode;
            }
            for (size_t i = 0; i < count; ++i) crc = Crc32::updateByte(crc, buffer[i]);
            yield();
        }
        if (crc != _crc) { _message = F("Staged flash checksum mismatch; installation was not queued"); return; }
        eboot_command_write(&command);
        _readbackOk = true;
    }
    void restorePower() {
        if (_powerChanged) { WiFi.setSleepMode(_previousSleep); _powerChanged = false; }
    }
    WiFiSleepType_t _previousSleep = WIFI_MODEM_SLEEP;
    Kind _kind = Kind::Firmware;
    size_t _bytes = 0;
    uint32_t _crc = UINT32_MAX, _stagingAddress = 0;
    uint8_t _originalMode = 0;
    bool _powerChanged = false, _committing = false, _readbackOk = false;
    String _message;
};
}  // namespace FirmwareUpdate
