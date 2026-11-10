#include "TestSupport.h"
#include "config/JournalStore.h"
#include <vector>
using namespace SettingsJournal;

class MemoryFlash : public Flash {
   public:
    std::array<uint8_t, 8192> bytes;
    int budget = INT32_MAX;
    unsigned changes = 0;
    bool failReads = false;
    MemoryFlash() { bytes.fill(255); }
    bool read(uint32_t address, void* data, size_t length) override {
        CHECK(address + length <= bytes.size() && address % 4 == 0 && length % 4 == 0);
        if (failReads) return false;
        std::memcpy(data, bytes.data() + address, length); return true;
    }
    bool erase(uint32_t address) override {
        CHECK((address == 0 || address == 4096));
        if (budget-- <= 0) return false;
        ++changes; std::fill_n(bytes.begin() + address, 4096, 255); return true;
    }
    bool write(uint32_t address, const void* data, size_t length) override {
        CHECK(address + length <= bytes.size() && address % 4 == 0 && length % 4 == 0);
        const auto* source = static_cast<const uint8_t*>(data);
        for (size_t offset = 0; offset < length; offset += 4) {
            if (budget-- <= 0) return false;
            ++changes;
            for (size_t i = 0; i < 4; ++i) {
                CHECK((bytes[address + offset + i] & source[offset + i]) == source[offset + i]);
                bytes[address + offset + i] &= source[offset + i];
            }
        }
        return true;
    }
};
static std::vector<uint8_t> payload(size_t length, uint8_t seed) {
    std::vector<uint8_t> result(length);
    for (size_t i = 0; i < length; ++i) result[i] = static_cast<uint8_t>(seed + i * 37);
    return result;
}
static std::vector<uint8_t> load(MemoryFlash& flash) {
    Store rebooted(flash, 0, 4096);
    std::vector<uint8_t> result(Store::MAX_PAYLOAD); size_t size = 0;
    CHECK(rebooted.load(result.data(), result.size(), size)); result.resize(size); return result;
}
static void powerCuts(const MemoryFlash& checkpoint, const std::vector<uint8_t>& previous,
                      const std::vector<uint8_t>& replacement) {
    MemoryFlash gold = checkpoint; gold.changes = 0;
    Store trial(gold, 0, 4096); CHECK(trial.save(replacement.data(), replacement.size()));
    const unsigned operations = gold.changes;
    for (unsigned cut = 0; cut <= operations; ++cut) {
        MemoryFlash interrupted = checkpoint; interrupted.budget = cut;
        Store writer(interrupted, 0, 4096);
        const bool complete = writer.save(replacement.data(), replacement.size());
        interrupted.budget = INT32_MAX;
        const auto recovered = load(interrupted);
        CHECK(recovered == (complete ? replacement : previous));
    }
    std::printf("  recovered settings across %u simulated write/erase power cuts\n", operations + 1);
}
static void tests() {
    MemoryFlash flash;
    Store initial(flash, 0, 4096);
    const auto first = payload(777, 5), second = payload(1499, 17), third = payload(2042, 22);
    CHECK(initial.save(first.data(), first.size())); CHECK(load(flash) == first);
    powerCuts(flash, first, second);
    Store alternate(flash, 0, 4096); CHECK(alternate.save(second.data(), second.size()));
    CHECK(load(flash) == second);
    powerCuts(flash, second, third);
    // Damage the newest slot's payload: recover the previous committed copy.
    flash.bytes[4096 + 99] ^= 1;
    CHECK(load(flash) == first);
    const auto before = flash.bytes;
    Store invalid(flash, 0, 0); CHECK(!invalid.save(first.data(), first.size())); CHECK(flash.bytes == before);
    Store limits(flash, 0, 4096);
    CHECK(!limits.save(first.data(), 0));
    const auto huge = payload(2043, 1); CHECK(!limits.save(huge.data(), huge.size()));
    CHECK(flash.bytes == before);
    flash.failReads = true;
    CHECK(!limits.save(first.data(), first.size()) && flash.bytes == before);
    flash.failReads = false;

    MemoryFlash legacy;
    std::memcpy(legacy.bytes.data(), "NVS1", 4);
    legacy.bytes[4] = first.size() >> 8; legacy.bytes[5] = first.size();
    std::memcpy(legacy.bytes.data() + 6, first.data(), first.size());
    CHECK(load(legacy) == first);
    powerCuts(legacy, first, second);
    Store migrate(legacy, 0, 4096); CHECK(migrate.save(second.data(), second.size()));
    CHECK(load(legacy) == second);
}
int main() { return runTests(tests, "dual-sector settings journal/power failure/migration"); }
