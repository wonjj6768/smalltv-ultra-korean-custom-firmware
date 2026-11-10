// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include "runtime/Crc32.h"

namespace SettingsJournal {
class Flash {
   public:
    virtual ~Flash() = default;
    virtual bool read(uint32_t address, void* data, size_t length) = 0;
    virtual bool erase(uint32_t address) = 0;
    virtual bool write(uint32_t address, const void* data, size_t length) = 0;
};

// Both slots occupy one erase sector. The first 2 KiB retain the NVS1 layout
// for migration; new records add a sequence, checksum and final commit word.
// Only the inactive sector is erased. A reset during any write leaves the
// previous committed record available. Addresses are checked by the adapter.
class Store {
   public:
    static constexpr size_t DATA_SIZE = 2048;
    static constexpr size_t MAX_PAYLOAD = DATA_SIZE - 6;
    static constexpr uint32_t COMMIT = 0x324a564e;
    Store(Flash& flash, uint32_t first, uint32_t second) : _flash(flash), _slots{first, second} {}

    bool load(uint8_t* out, size_t capacity, size_t& length) {
        if (!out || !validSlots() || !refresh()) return false;
        const auto& selected = _records[_active];
        if (selected.length > capacity || !readPayload(_active, out, selected.length)) return false;
        length = selected.length; return true;
    }
    bool save(const uint8_t* payload, size_t length) {
        if (!validSlots() || !payload || !length || length > MAX_PAYLOAD) return false;
        refresh();
        if (_readError) return false;
        const int target = _active == 0 ? 1 : 0;
        const uint32_t sequence = _active >= 0 ? _records[_active].sequence + 1 : 1;
        if (!_flash.erase(_slots[target])) return false;
        alignas(4) std::array<uint8_t, 256> block{};
        uint32_t checksum = UINT32_MAX;
        const size_t total = length + 6;
        for (size_t offset = 0; offset < total; offset += block.size()) {
            block.fill(255);
            const size_t count = std::min(block.size(), total - offset);
            for (size_t i = 0; i < count; ++i) {
                const size_t index = offset + i;
                uint8_t value;
                if (index < 4) value = static_cast<uint8_t>("NVS1"[index]);
                else if (index == 4) value = static_cast<uint8_t>(length >> 8);
                else if (index == 5) value = static_cast<uint8_t>(length);
                else value = payload[index - 6];
                block[i] = value; checksum = Crc32::updateByte(checksum, value);
            }
            if (!_flash.write(_slots[target] + offset, block.data(), (count + 3) & ~size_t(3))) return false;
        }
        for (size_t i = 0; i < 4; ++i) checksum = Crc32::updateByte(checksum, static_cast<uint8_t>(sequence >> (i * 8)));
        alignas(4) uint32_t footer[] = {COMMIT, sequence, checksum};
        if (!_flash.write(_slots[target] + DATA_SIZE, footer, sizeof(footer))) return false;
        const uint32_t marker = COMMIT;
        if (!_flash.write(_slots[target] + DATA_SIZE + 12, &marker, sizeof(marker))) return false;
        const auto verified = inspect(target);
        return verified.valid && !verified.legacy && verified.sequence == sequence && verified.length == length;
    }
   private:
    struct Record { bool valid = false, legacy = false; uint32_t sequence = 0; size_t length = 0; };
    bool validSlots() const { return _slots[0] != _slots[1] && !(_slots[0] % 4096) && !(_slots[1] % 4096); }
    bool read(uint32_t address, void* data, size_t length) {
        if (_flash.read(address, data, length)) return true;
        _readError = true; return false;
    }
    bool readPayload(int slot, uint8_t* out, size_t length) {
        // Read aligned blocks while the NVS1 payload itself starts at byte six.
        alignas(4) std::array<uint8_t, 256> bytes{};
        size_t copied = 0;
        for (size_t offset = 0; copied < length; offset += bytes.size()) {
            const size_t remaining = length + 6 - offset;
            const size_t count = std::min(bytes.size(), (remaining + 3) & ~size_t(3));
            if (!read(_slots[slot] + offset, bytes.data(), count)) return false;
            const size_t start = offset == 0 ? 6 : 0;
            const size_t take = std::min(length - copied, count - start);
            std::memcpy(out + copied, bytes.data() + start, take); copied += take;
        }
        return true;
    }
    Record inspect(int slot) {
        alignas(4) std::array<uint8_t, 8> header{};
        alignas(4) std::array<uint32_t, 4> footer{};
        if (!read(_slots[slot], header.data(), header.size()) || std::memcmp(header.data(), "NVS1", 4) != 0 ||
            !read(_slots[slot] + DATA_SIZE, footer.data(), sizeof(footer))) return {};
        const size_t length = static_cast<size_t>(header[4]) * 256 + header[5];
        if (!length || length > MAX_PAYLOAD) return {};
        const bool legacy = slot == 0 && std::all_of(footer.begin(), footer.end(), [](uint32_t word) { return word == UINT32_MAX; });
        if (legacy) return {true, true, 0, length};
        if (footer[0] != COMMIT || footer[3] != COMMIT) return {};
        uint32_t checksum = UINT32_MAX;
        alignas(4) std::array<uint8_t, 256> block{};
        const size_t total = length + 6;
        for (size_t offset = 0; offset < total; offset += block.size()) {
            const size_t count = std::min(block.size(), total - offset);
            if (!read(_slots[slot] + offset, block.data(), (count + 3) & ~size_t(3))) return {};
            for (size_t i = 0; i < count; ++i) checksum = Crc32::updateByte(checksum, block[i]);
        }
        for (size_t i = 0; i < 4; ++i) checksum = Crc32::updateByte(checksum, static_cast<uint8_t>(footer[1] >> (i * 8)));
        if (checksum != footer[2]) return {};
        return {true, false, footer[1], length};
    }
    bool refresh() {
        _readError = false;
        _records[0] = inspect(0); _records[1] = inspect(1); _active = -1;
        for (int i = 0; i < 2; ++i) {
            if (!_records[i].valid) continue;
            if (_active < 0 || (_records[_active].legacy && !_records[i].legacy) ||
                (!_records[i].legacy && !_records[_active].legacy &&
                 static_cast<int32_t>(_records[i].sequence - _records[_active].sequence) > 0)) _active = i;
        }
        return _active >= 0;
    }
    Flash& _flash;
    std::array<uint32_t, 2> _slots;
    std::array<Record, 2> _records{};
    int _active = -1;
    bool _readError = false;
};
}  // namespace SettingsJournal
