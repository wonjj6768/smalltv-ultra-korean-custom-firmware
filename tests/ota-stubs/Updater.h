#pragma once
#include "Arduino.h"
#include "ESP8266WiFi.h"
#include "eboot_command.h"
#include "flash_hal.h"
#define U_FLASH 0
#define U_FS 100

// Model the SDK's capacity reservation, reset callback, byte-2 adaptation and
// copy command ordering. Integrity logic remains in the production backend.
struct TestUpdater {
    bool beginFails = false, writeFails = false, endFails = false, skipCommand = false, badCommand = false;
    bool running = false;
    size_t size = 0, start = 0, corruptAt = SIZE_MAX;
    int command = 0;
    unsigned commits = 0, aborts = 0;
    std::vector<uint8_t> received;
    std::function<void()> ended;
    String getErrorString() const { return "SDK error"; }
    bool isRunning() const { return running; }
    void onEnd(std::function<void()> callback) { ended = std::move(callback); }
    bool begin(size_t capacity, int kind) {
        if (running) return false;
        if (ended) ended();
        WiFi.sleep = WIFI_NONE_SLEEP;
        if (beginFails) return false;
        running = true; size = capacity; start = FS_PHYS_ADDR - ((capacity + 4095) & ~size_t(4095));
        command = kind; received.clear(); return true;
    }
    bool setMD5(const char* md5) { return md5 && std::strlen(md5) == 32; }
    size_t write(uint8_t* data, size_t length) {
        if (!running || writeFails || received.size() + length > size) return 0;
        received.insert(received.end(), data, data + length); return length;
    }
    bool end(bool acceptRemaining) {
        if (!running) { if (ended) ended(); return false; }
        if (endFails || (!acceptRemaining && received.size() != size)) {
            running = false; ++aborts; if (ended) ended(); return false;
        }
        ++commits;
        std::copy(received.begin(), received.end(), ESP.flash.begin() + start);
        if (command == U_FLASH && received.size() > 2) ESP.flash[start + 2] = ESP.getFlashChipMode();
        if (corruptAt < received.size()) ESP.flash[start + corruptAt] ^= 1;
        if (!skipCommand) {
            eboot_command copy{}; copy.action = ACTION_COPY_RAW; copy.args[0] = start;
            copy.args[1] = command == U_FLASH ? 0 : FS_PHYS_ADDR; copy.args[2] = received.size() + (badCommand ? 1 : 0);
            eboot_command_write(&copy);
        }
        running = false; if (ended) ended(); return true;
    }
};
inline TestUpdater Update;
