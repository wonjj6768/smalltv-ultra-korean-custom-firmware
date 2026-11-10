// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#if defined(SMALLTV_PERSONAL_WIFI)
#include "personal_wifi.h"
#endif

namespace PersonalWiFi {
#if defined(SMALLTV_PERSONAL_WIFI)
static constexpr bool enabled = true;
inline const char* ssid() { return PERSONAL_WIFI_SSID; }
inline const char* password() { return PERSONAL_WIFI_PASSWORD; }
inline const char* imageMarker() { return PERSONAL_WIFI_IMAGE_MARKER; }
#else
static constexpr bool enabled = false;
inline const char* ssid() { return nullptr; }
inline const char* password() { return nullptr; }
inline const char* imageMarker() { return nullptr; }
#endif
}  // namespace PersonalWiFi
