#include "TestSupport.h"
#include "wireless/WiFiManager.h"
#define time test_time
#include "../../src/ntp/NTPClient.cpp"
#undef time

ConfigManager configManager;
bool WiFiManager::isConnected() { return WiFi.online; }

static void tests() {
    setUtc(utc(2026, 11, 11));
    NTPClient ntp;
    ntp.begin(); ntp.loop();
    CHECK(ntp.isSyncing() && configTimeCalls == 1);
    delay(1000); ntp.loop();
    CHECK(ntp.isSyncing() && !ntp.lastSyncOk() && ntp.lastSyncTime() == 0);
    timeCallback(false); ntp.loop();
    CHECK(!ntp.lastSyncOk());  // A manual settimeofday is not an NTP response.
    delay(10000); ntp.loop();
    CHECK(!ntp.isSyncing() && !ntp.lastSyncOk());
    timeCallback(true); ntp.loop();  // Late native response still counts.
    CHECK(ntp.lastSyncOk() && ntp.lastSyncTime() == test_time(nullptr));
    const auto previous = ntp.lastSyncTime();
    CHECK(ntp.syncNow() && ntp.isSyncing());
    delay(1000); ntp.loop();
    CHECK(ntp.lastSyncTime() == previous);
    timeCallback(true); ntp.loop();

    CHECK(ntp.lastSyncTime() > previous && !ntp.isSyncing());
    const auto calls = configTimeCalls;
    delay(3600000); timeCallback(true); ntp.loop();
    CHECK(ntp.lastSyncOk() && configTimeCalls == calls);  // Native periodic SNTP stays alive.
    WiFi.online = false; ntp.loop();
    CHECK(!ntp.syncNow());
    WiFi.online = true; ntp.loop();
    CHECK(ntp.isSyncing() && configTimeCalls == calls + 1);
    timeCallback(true); ntp.loop();

    const auto changes = configTimeCalls;
    CHECK(ntp.syncNow());
    ntp.configurationChanged();  // Must restart even during an active request.
    CHECK(configTimeCalls == changes + 2 && ntp.isSyncing());
    timeCallback(true); ntp.loop();
    WiFi.online = false;
    ntp.configurationChanged();
    CHECK(!ntp.isSyncing() && configTimeCalls == changes + 3);
    WiFi.online = true;

    g_simMs = UINT32_MAX - 5000ULL;
    NTPClient wrap;
    wrap.begin(0, 0); wrap.loop();
    CHECK(wrap.isSyncing() && sntp_update_delay_MS_rfc_not_less_than_15000() == 15000);
    delay(11000); wrap.loop();
    CHECK(!wrap.isSyncing() && !wrap.lastSyncOk());
    const auto wrapCalls = configTimeCalls;
    delay(1000); wrap.loop();
    CHECK(configTimeCalls == wrapCalls);
    delay(300000); wrap.loop();
    CHECK(wrap.isSyncing() && configTimeCalls == wrapCalls + 1);
    timeCallback(true); wrap.loop();
    CHECK(wrap.lastSyncOk());
}
int main() { return runTests(tests, "NTP response/retry/rollover"); }
