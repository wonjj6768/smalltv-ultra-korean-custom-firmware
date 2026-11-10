#include "TestSupport.h"
#include "../../src/wireless/WiFiManager.cpp"
ConfigManager configManager;

static void tests() {
    WiFi.online = false;
    std::string ssid = "saved-network";
    WiFiManager manager(ssid.c_str(), "password", "Setup", "");
    ssid = std::string(400, 'x');  // Owner is free to replace its configuration.
    manager.begin();
    CHECK(manager.isApMode());
    CHECK(!WiFi.flashPersistence && WiFi.autoReconnect && WiFi.sleepMode == WIFI_MODEM_SLEEP);
    delay(30001); manager.loop();
    CHECK(WiFi.currentMode == WIFI_AP_STA && WiFi.lastSsid == "saved-network");
    WiFi.online = true; manager.loop();
    CHECK(!manager.isApMode() && WiFi.currentMode == WIFI_STA);
    WiFi.online = false; delay(30001); manager.loop();
    CHECK(WiFi.reconnects == 1);
    delay(1000); manager.loop(); CHECK(WiFi.reconnects == 1);
    WiFi.online = true;
    CHECK(manager.connectToNetwork("replacement", "new-password"));
    CHECK(WiFi.lastSsid == "replacement");
    JsonArray networks;
    WiFiManager::scanNetworks(networks);
    CHECK(WiFi.scansFreed == 1);
    WiFi.online = false;
    const auto before = g_simMs;
    WiFiManager empty("", "", "Setup", ""); empty.begin();
    CHECK(g_simMs == before && empty.isApMode());
}
int main() { return runTests(tests, "WiFi recovery/scan/power"); }
