#pragma once
#include "IPAddress.h"
enum { WIFI_STA, WIFI_AP, WIFI_AP_STA, WIFI_MODEM_SLEEP, WIFI_NONE_SLEEP, WL_CONNECTED = 10 };
struct FakeWiFi {
    bool online = true;
    bool dnsOk = true;
    unsigned dnsRequests = 0;
    int currentMode = WIFI_STA;
    int sleepMode = WIFI_NONE_SLEEP;
    int reconnects = 0;
    int starts = 0;
    int scansFreed = 0;
    bool autoReconnect = false;
    bool flashPersistence = true;
    String lastSsid;
    int status() const { return online ? WL_CONNECTED : 0; }
    int hostByName(const char*, IPAddress&, uint32_t) { ++dnsRequests; return dnsOk ? 1 : 0; }
    void persistent(bool enabled) { flashPersistence = enabled; }
    void setAutoReconnect(bool enabled) { autoReconnect = enabled; }
    void setSleepMode(int mode) { sleepMode = mode; }
    void mode(int mode) { currentMode = mode; }
    void begin(const char* ssid, const char*) { ++starts; lastSsid = ssid; }
    void reconnect() { ++reconnects; }
    void softAP(const char*, const char*) {}
    void softAPdisconnect(bool) {}
    IPAddress localIP() const { return {}; }
    IPAddress softAPIP() const { return {}; }
    String SSID(int = 0) const { return lastSsid; }
    int RSSI(int) const { return -50; }
    int encryptionType(int) const { return 0; }
    int8_t scanNetworks() { return 3; }
    void scanDelete() { ++scansFreed; }
};
inline FakeWiFi WiFi;
