#pragma once
#include "Arduino.h"
class ConfigManager {
   public:
    bool enabled = true;
    int gridX = 60;
    int gridY = 127;
    const char* key = "test-key";
    bool isWeatherEnabled() const { return enabled; }
    bool isClockEnabled() const { return true; }
    const char* getWeatherKmaApiKey() const { return key; }
    float getWeatherLatitude() const { return 37.566F; }
    float getWeatherLongitude() const { return 126.9784F; }
    int getWeatherKmaGridX() const { return gridX; }
    int getWeatherKmaGridY() const { return gridY; }
    const char* getNtpServer() const { return "pool.ntp.org"; }
    int getTimezoneOffsetMinutes() const { return 540; }
};
