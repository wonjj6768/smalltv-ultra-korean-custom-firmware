#pragma once
#include "Arduino.h"
struct TestWiFi { String macAddress() { return "00:11:22:33:44:55"; } };
inline TestWiFi WiFi;
