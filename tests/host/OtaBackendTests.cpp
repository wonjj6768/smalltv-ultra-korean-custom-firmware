#include "TestSupport.h"
#include "update/EspUpdateBackend.h"
#include <vector>
using namespace FirmwareUpdate;

static void resetSdk() {
    Update = TestUpdater(); eboot_command_clear(); testCommandWrites = 0;
    WiFi.sleep = WIFI_LIGHT_SLEEP; ESP.failReadAt = SIZE_MAX; ESP.readDelay = 0; ESP.onRead = nullptr;
}
static void tests() {
    std::vector<uint8_t> image(6209, 0x37); image[0] = 0xe9; image[2] = 0; // SDK adapts QIO -> DIO.
    for (Kind kind : {Kind::Firmware, Kind::FilesystemGzip}) {
        resetSdk(); EspUpdateBackend candidate;
        CHECK(candidate.begin(16384, kind, nullptr)); CHECK(WiFi.sleep == WIFI_NONE_SLEEP);
        for (size_t offset = 0; offset < image.size(); ++offset) CHECK(candidate.write(image.data()+offset, 1) == 1);
        ESP.onRead = [] { CHECK(!testCommandQueued); };
        CHECK(candidate.commit()); CHECK(testCommandQueued && testCommandWrites == 2);
        CHECK(testCommand.args[2] == image.size()); CHECK(WiFi.sleep == WIFI_LIGHT_SLEEP);
    }
    for (size_t offset : {0U, 2U, 33U, 256U, 6208U}) {
        resetSdk(); EspUpdateBackend candidate; CHECK(candidate.begin(16384, Kind::Firmware, nullptr));
        CHECK(candidate.write(image.data(), image.size()) == image.size()); Update.corruptAt = offset;
        CHECK(!candidate.commit()); CHECK(!testCommandQueued); CHECK(WiFi.sleep == WIFI_LIGHT_SLEEP);
    }
    for (int failure = 0; failure < 5; ++failure) {
        resetSdk(); EspUpdateBackend candidate; CHECK(candidate.begin(16384, Kind::Firmware, nullptr));
        CHECK(candidate.write(image.data(), image.size()) == image.size());
        if (failure == 0) ESP.failReadAt = 0;
        if (failure == 1) Update.skipCommand = true;
        if (failure == 2) Update.badCommand = true;
        if (failure == 3) ESP.readDelay = 1000;
        if (failure == 4) Update.endFails = true;
        CHECK(!candidate.commit() && !testCommandQueued); CHECK(WiFi.sleep == WIFI_LIGHT_SLEEP);
    }
    {
        resetSdk(); EspUpdateBackend candidate; CHECK(candidate.begin(16384, Kind::Firmware, nullptr));
        CHECK(candidate.write(image.data(), image.size()) == image.size()); candidate.abort();
        CHECK(Update.commits == 0 && Update.aborts == 1 && !testCommandQueued); CHECK(WiFi.sleep == WIFI_LIGHT_SLEEP);
        Update.beginFails = true; CHECK(!candidate.begin(16384, Kind::Firmware, nullptr)); CHECK(WiFi.sleep == WIFI_LIGHT_SLEEP);
        Update.beginFails = false; CHECK(candidate.begin(16384, Kind::Firmware, nullptr)); Update.writeFails = true;
        CHECK(candidate.write(image.data(), image.size()) == 0); candidate.abort(); CHECK(!testCommandQueued);
    }
}
int main() { return runTests(tests, "actual ESP OTA backend/flash readback/boot command/power"); }
