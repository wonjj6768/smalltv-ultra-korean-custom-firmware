#include "TestSupport.h"
#include "../../src/config/SecureStorage.cpp"
#include "../../src/config/ConfigManager.cpp"

static void tests() {
    SecureStorage::setSalt("test-salt");
    TestFilesystem::files["/config.json"] = R"({"wifi_ssid":"saved-router","wifi_password":"saved-password","ntp_server":"time.example.test","weather_kma_api_key":"private-key","display_brightness":48,"clock_enabled":false,"weather_enabled":false})";
    ConfigManager original;
    CHECK(original.load());
    CHECK(std::string(original.getSSID()) == "saved-router");
    CHECK(std::string(original.getNtpServer()) == "time.example.test");
    CHECK(original.getDisplayBrightness() == 48);
    CHECK(!original.isClockEnabled() && !original.isWeatherEnabled());
    const auto saved = ESP.flash;
    const auto files = TestFilesystem::files;
    const auto writes = ESP.mutations;
    for (int i=0;i<10;++i) CHECK(original.save());
    CHECK(ESP.mutations == writes); // No repeated flash writes for unchanged settings.
    ConfigManager reboot;
    CHECK(reboot.load() && std::string(reboot.getNtpServer()) == "time.example.test");
    CHECK(ESP.mutations == writes);
    CHECK(!reboot.isClockEnabled() && !reboot.isWeatherEnabled());

    // A replacement filesystem contains defaults, but the device settings win.
    TestFilesystem::files.clear();
    TestFilesystem::files["/config.json"] = R"({"weather_kma_api_key":"","display_brightness":60})";
    ConfigManager afterFs;
    CHECK(afterFs.load());
    CHECK(std::string(afterFs.getWeatherKmaApiKey()) == "private-key" && afterFs.getDisplayBrightness() == 48);
    CHECK(std::string(afterFs.getSSID()) == "saved-router");
    CHECK(TestFilesystem::files["/config.json"].find("private-key") != std::string::npos);
    CHECK(ESP.mutations == writes);

    TestFilesystem::mountable = false;
    ConfigManager damagedFs;
    CHECK(damagedFs.load() && damagedFs.hasSettingsSnapshot() && damagedFs.settingsFilePending());
    CHECK(std::string(damagedFs.getSSID()) == "saved-router");
    damagedFs.setDisplayBrightness(35);
    CHECK(damagedFs.save());
    ConfigManager stillDamaged;
    CHECK(stillDamaged.load() && stillDamaged.getDisplayBrightness() == 35);
    TestFilesystem::mountable = true;

    for (int cut : {0,1,20,100,200}) {
        ESP.flash = saved; ESP.mutationBudget = INT_MAX; TestFilesystem::files = files;
        ConfigManager candidate; CHECK(candidate.load());
        candidate.setWeatherKmaApiKey("replacement-key"); candidate.setWiFi("new-router", "new-password");
        ESP.mutationBudget = cut;
        const bool committed = candidate.save();
        ESP.mutationBudget = INT_MAX;
        ConfigManager recovered; CHECK(recovered.load());
        CHECK(std::string(recovered.getWeatherKmaApiKey()) == (committed ? "replacement-key" : "private-key"));
        CHECK(std::string(recovered.getSSID()) == (committed ? "new-router" : "saved-router"));
    }
    ESP.flash = saved; TestFilesystem::files = files;
    ConfigManager shortFile; CHECK(shortFile.load());
    TestFilesystem::writeLimit = 20;
    shortFile.setDisplayBrightness(72);
    CHECK(shortFile.save() && shortFile.settingsFilePending());
    CHECK(TestFilesystem::files["/config.json"] == files.at("/config.json"));
    TestFilesystem::writeLimit = SIZE_MAX;
    ConfigManager recoveredFile; CHECK(recoveredFile.load() && recoveredFile.getDisplayBrightness() == 72);
    CHECK(!recoveredFile.settingsFilePending());

    ConfigManager renameFailure; CHECK(renameFailure.load());
    TestFilesystem::renameFails = true; renameFailure.setNtpServer("new-time.example.test");
    CHECK(renameFailure.save() && renameFailure.settingsFilePending());
    TestFilesystem::renameFails = false;
    ConfigManager renamed; CHECK(renamed.load() && std::string(renamed.getNtpServer()) == "new-time.example.test");

    {
        const auto intactFlash = ESP.flash;
        const auto intactFiles = TestFilesystem::files;
        const auto readWord = [](size_t at) {
            uint32_t word = 0; std::memcpy(&word, ESP.flash.data() + at, sizeof(word)); return word;
        };
        const uint32_t firstSequence = readWord(primaryAddress() + SettingsJournal::Store::DATA_SIZE + 4);
        const uint32_t mirrorSequence = readWord(mirrorAddress() + SettingsJournal::Store::DATA_SIZE + 4);
        const size_t newest = static_cast<int32_t>(firstSequence - mirrorSequence) > 0 ? primaryAddress() : mirrorAddress();
        ESP.flash[newest + 16] ^= 1; // Newest encrypted payload fails its CRC.
        ConfigManager fallback; CHECK(fallback.load());
        CHECK(std::string(fallback.getNtpServer()) == "new-time.example.test");
        ESP.flash = intactFlash; TestFilesystem::files = intactFiles;
    }

    // A CRC failure in the newest sector must not roll a newer config.json back.
    {
        const auto intactFlash = ESP.flash;
        const auto intactFiles = TestFilesystem::files;
        JsonDocument newest;
        CHECK(!deserializeJson(newest, TestFilesystem::files["/config.json"]));
        const uint32_t generation = newest["settings_generation"];
        newest["settings_generation"] = generation + 1;
        newest["ntp_server"] = "filesystem-newer.example.test";
        TestFilesystem::files["/config.json"].clear();
        CHECK(serializeJson(newest, TestFilesystem::files["/config.json"]) > 0);
        ConfigManager newerFile; CHECK(newerFile.load());
        CHECK(std::string(newerFile.getNtpServer()) == "filesystem-newer.example.test");
        ConfigManager savedNewerFile; CHECK(savedNewerFile.load());
        CHECK(std::string(savedNewerFile.getNtpServer()) == "filesystem-newer.example.test");
        ESP.flash = intactFlash; TestFilesystem::files = intactFiles;

        newest["settings_generation"] = generation + 2;
        newest["ntp_server"] = "temporary-newer.example.test";
        serializeJson(newest, TestFilesystem::files["/config.json.tmp"]);
        ConfigManager newerTemp; CHECK(newerTemp.load());
        CHECK(std::string(newerTemp.getNtpServer()) == "temporary-newer.example.test");
        ESP.flash = intactFlash; TestFilesystem::files = intactFiles;
    }

    // A failed oversized journal transaction must not poison the live document.
    const String oldKey = renamed.secure.get("settings", "");
    CHECK(!renamed.secure.put("too-big", std::string(3000, 'x').c_str()));
    CHECK(renamed.secure.get("settings", "") == oldKey);
    CHECK(renamed.save());
    CHECK(renamed.secure.clear());
    SecureStorage empty; CHECK(empty.begin() && empty.get("settings", "").isEmpty());
}
int main() { return runTests(tests, "actual settings/storage/update/power failure"); }
