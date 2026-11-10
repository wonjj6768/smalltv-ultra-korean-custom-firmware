// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * SmallTV-Ultra Korean Custom Firmware
 * Copyright (C) 2026 Times-Z
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <array>
#include <memory>
#include <new>
#include <Logger.h>
#include <ESP8266WiFi.h>
#include <flash_hal.h>
#include <user_interface.h>
#include <BearSSLHelpers.h>
#include "config/SecureStorage.h"
#include "config/JournalStore.h"

namespace {
String kvSalt;
std::array<uint8_t, 32> cachedKey{};
bool keyReady = false;

uint32_t primaryAddress() { return EEPROM_start - 0x40200000UL; }
uint32_t mirrorAddress() { return primaryAddress() - FLASH_SECTOR_SIZE; }
bool validLayout() {
    return primaryAddress() >= FLASH_SECTOR_SIZE && mirrorAddress() >= FS_PHYS_ADDR + FS_PHYS_SIZE &&
           primaryAddress() + FLASH_SECTOR_SIZE <= ESP.getFlashChipRealSize();
}
class NativeFlash : public SettingsJournal::Flash {
    static bool allowed(uint32_t address, size_t length) {
        if (!validLayout() || !length || length > FLASH_SECTOR_SIZE) return false;
        for (const uint32_t base : {primaryAddress(), mirrorAddress()})
            if (address >= base && address - base <= FLASH_SECTOR_SIZE - length) return true;
        return false;
    }
   public:
    bool read(uint32_t address, void* data, size_t length) override {
        return allowed(address, length) && ESP.flashRead(address, static_cast<uint32_t*>(data), length);
    }
    bool erase(uint32_t address) override {
        return (address == primaryAddress() || address == mirrorAddress()) && validLayout() &&
               ESP.flashEraseSector(address / FLASH_SECTOR_SIZE);
    }
    bool write(uint32_t address, const void* data, size_t length) override {
        return allowed(address, length) && ESP.flashWrite(address, static_cast<const uint32_t*>(data), length);
    }
};
NativeFlash& nativeFlash() { static NativeFlash flash; return flash; }
SettingsJournal::Store journal() { return {nativeFlash(), primaryAddress(), mirrorAddress()}; }
void deriveKey() {
    if (keyReady) return;
    const String input = WiFi.macAddress() + String(system_get_chip_id()) + kvSalt;
    br_sha256_context context;
    br_sha256_init(&context);
    br_sha256_update(&context, input.c_str(), input.length());
    br_sha256_out(&context, cachedKey.data());
    keyReady = true;
}
}  // namespace

void SecureStorage::setSalt(const String& salt) { kvSalt = salt; keyReady = false; }
SecureStorage::SecureStorage(size_t eepromSize) : _eepromSize(eepromSize), _doc() {}

bool SecureStorage::begin() {
    if (_ready) return true;
    if (!validLayout() || _eepromSize < 7 || _eepromSize > SettingsJournal::Store::DATA_SIZE) {
        Logger::error("No safe settings journal region for this flash layout", "SecureStorage");
        return false;
    }
    if (!loadToMemory()) _doc.clear();
    _ready = true;
    return true;
}

bool SecureStorage::loadToMemory() {
    std::unique_ptr<uint8_t[]> bytes(new (std::nothrow) uint8_t[SettingsJournal::Store::MAX_PAYLOAD]);
    if (!bytes) return false;
    size_t length = 0;
    if (!journal().load(bytes.get(), _eepromSize - 6, length)) return false;
    deriveKey();
    for (size_t i = 0; i < length; ++i) bytes[i] ^= cachedKey[i % cachedKey.size()];
    const auto error = deserializeJson(_doc, bytes.get(), length);
    if (error || !_doc.is<JsonObject>()) { _doc.clear(); return false; }
    return true;
}

bool SecureStorage::flushDocument(const JsonDocument& document) {
    if (document.overflowed()) return false;
    const size_t expected = measureJson(document);
    if (!expected || expected > _eepromSize - 6) {
        Logger::error("Settings exceed journal capacity; previous record was kept", "SecureStorage");
        return false;
    }
    String serialized;
    if (!serialized.reserve(expected) || serializeJson(document, serialized) != expected) return false;
    const size_t aligned = (expected + 3) & ~size_t(3);
    std::unique_ptr<uint32_t[]> storage(new (std::nothrow) uint32_t[aligned / 4]);
    if (!storage) return false;
    auto* bytes = reinterpret_cast<uint8_t*>(storage.get());
    deriveKey();
    for (size_t i = 0; i < expected; ++i) bytes[i] = serialized.charAt(i) ^ cachedKey[i % cachedKey.size()];
    return journal().save(bytes, expected);
}

bool SecureStorage::putMany(const Entry* entries, size_t count) {
    if ((!_ready && !begin()) || !entries || !count) return false;
    bool changed = false;
    for (size_t i = 0; i < count; ++i) {
        if (!entries[i].key || !entries[i].value) return false;
        const char* existing = _doc[entries[i].key] | static_cast<const char*>(nullptr);
        changed |= !existing || strcmp(existing, entries[i].value) != 0;
    }
    if (!changed) return true;
    JsonDocument pending(_doc);
    if (pending.overflowed()) return false;
    for (size_t i = 0; i < count; ++i)
        if (!pending[entries[i].key].set(entries[i].value)) return false;
    if (!flushDocument(pending)) return false;
    _doc = std::move(pending);
    return true;
}

bool SecureStorage::put(const char* key, const char* value) {
    const Entry entry{key, value};
    return putMany(&entry, 1);
}

bool SecureStorage::remove(const char* key) {
    if ((!_ready && !begin()) || !key) return false;
    if (_doc[key].isNull()) return true;
    JsonDocument pending(_doc);
    if (pending.overflowed()) return false;
    pending.remove(key);
    if (!flushDocument(pending)) return false;
    _doc = std::move(pending);
    return true;
}

bool SecureStorage::clear() {
    if (!_ready && !begin()) return false;
    JsonDocument empty;
    empty.to<JsonObject>();
    if (!flushDocument(empty)) return false;
    _doc.clear();
    return true;
}

String SecureStorage::get(const char* key, const char* fallback) {
    if (!_ready && !begin()) return fallback ? fallback : "";
    return _doc[key] | (fallback ? fallback : "");
}
