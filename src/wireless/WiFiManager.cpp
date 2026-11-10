// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * SmallTV-Ultra Korean Custom Firmware
 * Copyright (C) 2026 Times-Z
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#include <ArduinoJson.h>
#include <Logger.h>

#include "wireless/WiFiManager.h"
#include "config/ConfigManager.h"
#include "display/DisplayManager.h"
#include "runtime/Timing.h"

extern ConfigManager configManager;

static constexpr int LOADING_BAR_TEXT_X = 20;
static constexpr int LOADING_BAR_TEXT_Y = 60;
static constexpr int LOADING_BAR_Y = 110;

/**
 * @brief Delay in milliseconds between wifi connection attempts
 */
static constexpr uint32_t CONNECTION_TIMEOUT_MS = 10000;
static constexpr uint32_t CONNECTION_POLL_MS = 100;
static constexpr uint32_t LOADING_BAR_REDRAW_MS = 250;

/**
 * @brief WifiManager constructor
 *
 * @param staSsid The SSID for the WiFi station mode
 * @param staPass The password for the WiFi station mode
 * @param apSsid The SSID for the WiFi access point mode
 * @param apPass The password for the WiFi access point mode
 */
WiFiManager::WiFiManager(const char* staSsid, const char* staPass, const char* apSsid, const char* apPass)
    : _staSsid(staSsid), _staPass(staPass), _apSsid(apSsid), _apPass(apPass) {}

auto WiFiManager::begin() -> void {
    WiFi.persistent(false);
    WiFi.setAutoReconnect(true);
    WiFi.setSleepMode(WIFI_MODEM_SLEEP);
    if (!startStationMode()) {
        startAccessPointMode();
    }

    Logger::info("Wifi active", "WiFiManager");
    Logger::info(String("Mode : " + String(_apMode ? "AP" : "STA")).c_str(), "WiFiManager");
    Logger::info(String("SSID : " + String(_apMode ? _apSsid : _staSsid.c_str())).c_str(), "WiFiManager");
    Logger::info(String("IP   : " + getIP().toString()).c_str(), "WiFiManager");
}

void WiFiManager::loop() {
    if (isConnected()) {
        if (_apMode) {
            WiFi.softAPdisconnect(true);
            WiFi.mode(WIFI_STA);
            _apMode = false;
            WiFi.setSleepMode(WIFI_MODEM_SLEEP);
        }
        _nextReconnectMs = millis() + 30000UL;
        return;
    }
    if (_staSsid.isEmpty() || !Timing::due(millis(), _nextReconnectMs)) return;
    _nextReconnectMs = millis() + 30000UL;
    // Keep setup available while recovering from a router outage at boot.
    if (_apMode) {
        WiFi.mode(WIFI_AP_STA);
        WiFi.begin(_staSsid.c_str(), _staPass.c_str());
    } else {
        WiFi.reconnect();
    }
}

/**
 * @brief Attempts to connect the device to a WiFi network in station mode
 *
 * @return true if the device successfully connects to the WiFi network false otherwise
 */
auto WiFiManager::startStationMode() -> bool {
    if (_staSsid.isEmpty()) return false;
    WiFi.mode(WIFI_STA);
    WiFi.begin(_staSsid.c_str(), _staPass.c_str());
    const unsigned long startMs = millis();

    Logger::info("Connecting to WiFi...", "WiFiManager");

    while (WiFi.status() != WL_CONNECTED && millis() - startMs < CONNECTION_TIMEOUT_MS) {
        DisplayManager::update();
        delay(CONNECTION_POLL_MS);
    }

    if (WiFi.status() == WL_CONNECTED) {
        _apMode = false;
        return true;
    }

    return false;
}

void WiFiManager::scanNetworks(JsonArray& out) {
    Logger::info("Scanning WiFi networks...", "WiFiManager");

    int8_t networks = WiFi.scanNetworks();

    Logger::info(String("Found networks: " + String(networks)).c_str(), "WiFiManager");

    for (int i = 0; i < networks; ++i) {
        JsonObject obj = out.add<JsonObject>();

        auto rssiVal = static_cast<int>(WiFi.RSSI(i));

        obj["ssid"] = WiFi.SSID(i);                             // NOLINT(readability-misplaced-array-index)
        obj["rssi"] = rssiVal;                                  // NOLINT(readability-misplaced-array-index)
        obj["enc"] = static_cast<int>(WiFi.encryptionType(i));  // NOLINT(readability-misplaced-array-index)
    }
    WiFi.scanDelete();
}

auto WiFiManager::connectToNetwork(const char* ssid, const char* pass, uint32_t timeoutMs) -> bool {
    _staSsid = ssid;
    _staPass = pass;
    Logger::info(String("Connecting to " + String(ssid)).c_str(), "WiFiManager");

    constexpr int total_steps = 2;
    int step = 0;

    DisplayManager::pauseClock(15000);
    DisplayManager::clearScreen();
    DisplayManager::drawTextWrapped(LOADING_BAR_TEXT_X, LOADING_BAR_TEXT_Y, F("와이파이 연결 중..."), 2, LCD_WHITE,
                                    LCD_BLACK, true);
    DisplayManager::drawLoadingBar(static_cast<float>(step) / static_cast<float>(total_steps), LOADING_BAR_Y);

    WiFi.mode(WIFI_STA);
    WiFi.begin(_staSsid.c_str(), _staPass.c_str());
    WiFi.setAutoReconnect(true);
    WiFi.setSleepMode(WIFI_MODEM_SLEEP);

    uint32_t start = millis();
    uint32_t lastRedraw = 0;

    while (WiFi.status() != WL_CONNECTED && (millis() - start) < timeoutMs) {
        const uint32_t now = millis();
        if (now - lastRedraw >= LOADING_BAR_REDRAW_MS) {
            const float elapsed = static_cast<float>(now - start) / static_cast<float>(timeoutMs);
            DisplayManager::drawLoadingBar((elapsed > 1.0F ? 1.0F : elapsed) * 0.5F, LOADING_BAR_Y);
            lastRedraw = now;
        }
        delay(CONNECTION_POLL_MS);
    }

    step++;

    if (WiFi.status() == WL_CONNECTED) {
        _apMode = false;

        Logger::info(String("Connected: " + WiFi.localIP().toString()).c_str(), "WiFiManager");
        DisplayManager::drawTextWrapped(LOADING_BAR_TEXT_X, LOADING_BAR_TEXT_Y, F("연결되었습니다!"), 2, LCD_WHITE,
                                        LCD_BLACK, true);
        DisplayManager::drawTextWrapped(LOADING_BAR_TEXT_X, LOADING_BAR_TEXT_Y + ONE_LINE_SPACE,
                                        String(F("IP: ")) + WiFi.localIP().toString(), 2, LCD_WHITE, LCD_BLACK, true);

        DisplayManager::drawLoadingBar(1.0F, LOADING_BAR_Y);
        DisplayManager::pauseClock(5000);

        return true;
    }

    DisplayManager::drawTextWrapped(LOADING_BAR_TEXT_X, LOADING_BAR_TEXT_Y, F("연결에 실패했습니다!"), 2, LCD_WHITE,
                                    LCD_BLACK, true);
    Logger::warn("Failed to connect to WiFi", "WiFiManager");

    DisplayManager::drawLoadingBar(1.0F, LOADING_BAR_Y);
    DisplayManager::pauseClock(5000);

    startAccessPointMode();

    return false;
}

auto WiFiManager::isConnected() -> bool { return WiFi.status() == WL_CONNECTED; }

auto WiFiManager::getConnectedSSID() -> String { return WiFi.SSID(); }

/**
 * @brief Starts the WiFi Access Point (AP) mode
 *
 * @return true Always returns true to indicate the AP mode was started
 */
auto WiFiManager::startAccessPointMode() -> bool {
    WiFi.mode(WIFI_AP);
    WiFi.softAP(_apSsid, _apPass);

    _apMode = true;
    _nextReconnectMs = millis() + 30000UL;

    return true;
}

auto WiFiManager::isApMode() const -> bool { return _apMode; }

auto WiFiManager::getIP() const -> IPAddress { return _apMode ? WiFi.softAPIP() : WiFi.localIP(); }
