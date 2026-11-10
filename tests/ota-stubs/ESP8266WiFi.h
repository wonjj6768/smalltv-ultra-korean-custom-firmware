#pragma once
#include "Arduino.h"
enum WiFiSleepType_t { WIFI_NONE_SLEEP, WIFI_MODEM_SLEEP, WIFI_LIGHT_SLEEP };
struct TestWifi {
    WiFiSleepType_t sleep = WIFI_MODEM_SLEEP;
    WiFiSleepType_t getSleepMode() const { return sleep; }
    void setSleepMode(WiFiSleepType_t value) { sleep = value; }
};
inline TestWifi WiFi;
struct WiFiClient {
    bool connected = false;
};
