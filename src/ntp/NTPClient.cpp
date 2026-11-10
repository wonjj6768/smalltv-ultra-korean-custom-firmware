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

#include "ntp/NTPClient.h"
#include <ctime>
#include <array>
#include <algorithm>
#include <coredecls.h>
#include <Logger.h>
#include <wireless/WiFiManager.h>
#include "config/ConfigManager.h"
#include "runtime/Timing.h"
#include "display/DisplayManager.h"

extern ConfigManager configManager;

static constexpr const char* TAG = "NTPClient";

/**
 * @brief Default NTP server
 */
static constexpr const char* DEFAULT_NTP_SERVER1 = "pool.ntp.org";

/**
 * @brief miliseconds per second
 */
static constexpr unsigned long MILLIS_PER_SECOND = 1000UL;

/**
 * @brief Default NTP timeout in milliseconds
 */
static constexpr unsigned long DEFAULT_NTP_TIMEOUT_MS = 10000UL;

/**
 * @brief Reasonable epoch time to 2020/09/13
 */
static constexpr time_t REASONABLE_EPOCH = 1600000000UL;

/**
 * @brief Status buffer size
 */
static constexpr size_t STATUS_BUFFER_SIZE = 64U;

/**
 * @brief Year base for struct tm
 */
static constexpr int TM_YEAR_BASE = 1900;
static constexpr int SECONDS_PER_MINUTE = 60;
static uint32_t g_sntpIntervalMs = 3600UL * MILLIS_PER_SECOND;

// ESP8266's documented weak hook: keep native periodic SNTP running.
uint32_t sntp_update_delay_MS_rfc_not_less_than_15000() { return g_sntpIntervalMs; }

NTPClient::NTPClient() = default;

/**
 * @brief Initialize the NTP client
 * @param syncIntervalSeconds Sync interval in seconds (default: 1 hour)
 * @param maxRetries Maximum number of retries on failure (default: 3)
 *
 * @return void
 */
void NTPClient::begin(uint32_t syncIntervalSeconds, uint8_t maxRetries) {
    _syncIntervalSeconds = std::max<uint32_t>(15, std::min<uint32_t>(86400, syncIntervalSeconds));
    g_sntpIntervalMs = _syncIntervalSeconds * MILLIS_PER_SECOND;
    _maxRetries = std::max<uint8_t>(1, maxRetries);
    _lastStatus = "not started";
    _nextSyncAttemptMs = millis();
    settimeofday_cb([this](bool fromSntp) {
        // This callback can run inside yield(). Leave rendering/logging to loop().
        if (fromSntp) ++_syncNotifications;
    });

    Logger::info("NTP client initialized", TAG);
}

/**
 * @brief Main loop to handle periodic NTP sync
 *
 * @return void
 */
void NTPClient::loop() {
    if (_handledNotifications != _syncNotifications) {
        _handledNotifications = _syncNotifications;
        const time_t now = time(nullptr);
        if (now > REASONABLE_EPOCH) finishSync(true, now);
    }
    if (!WiFiManager::isConnected()) {
        _lastStatus = "network unavailable";
        _syncInProgress = false;
        _wasConnected = false;
        return;
    }

    if (!_wasConnected) {
        _wasConnected = true;
        _attempts = 0;
        _nextSyncAttemptMs = millis();
    }
    if (_syncInProgress) {
        pollSync();
        return;
    }

    if (Timing::due(millis(), _nextSyncAttemptMs)) {
        startSync();
    }
}

void NTPClient::applyConfiguration() {
    const char* srv = configManager.getNtpServer();
    const char* server1 = (srv != nullptr && srv[0] != '\0') ? srv : DEFAULT_NTP_SERVER1;
    // lwIP retains this pointer. Configuration strings may be replaced by the UI.
    snprintf(_serverName, sizeof(_serverName), "%s", server1);
    const long gmtOffsetSeconds =
        static_cast<long>(configManager.getTimezoneOffsetMinutes()) * static_cast<long>(SECONDS_PER_MINUTE);

    configTime(gmtOffsetSeconds, 0, _serverName, "time.google.com", "time.cloudflare.com");
}

void NTPClient::configurationChanged() {
    _attempts = 0;
    _wasConnected = WiFiManager::isConnected();
    if (_wasConnected) {
        startSync();
    } else {
        applyConfiguration();  // Timezone changes also apply while offline.
        _syncInProgress = false;
        _lastStatus = "network unavailable";
    }
}

/**
 * @brief Trigger an immediate NTP sync
 *
 * @return true if the asynchronous request was accepted
 */
auto NTPClient::syncNow() -> bool {
    if (!WiFiManager::isConnected()) {
        _lastStatus = "network unavailable";
        _lastOk = false;

        Logger::warn("Manual NTP sync requested but network is unavailable", TAG);

        return false;
    }

    if (!_syncInProgress) {
        _wasConnected = true;
        _attempts = 0;
        startSync();
    }
    return true;  // Request accepted; success requires a new SNTP callback.
}

void NTPClient::startSync() {
    Logger::info("Starting NTP sync...", TAG);
    _syncStartedMs = millis();
    _syncInProgress = true;
    if (_attempts < _maxRetries) ++_attempts;
    _lastStatus = "syncing";
    applyConfiguration();
}

void NTPClient::pollSync() {
    if (Timing::elapsed(millis(), _syncStartedMs) >= DEFAULT_NTP_TIMEOUT_MS) {
        finishSync(false);
    }
}

void NTPClient::finishSync(bool ok, time_t now) {
    _syncInProgress = false;
    // Allow the native hourly response to arrive before forcing a restart.
    const uint32_t retryMs = _attempts < _maxRetries ? 30000UL : 5UL * 60UL * MILLIS_PER_SECOND;
    _nextSyncAttemptMs = millis() + (ok ? g_sntpIntervalMs + 20000UL : retryMs);

    if (!ok) {
        _lastOk = false;
        _lastStatus = "sync failed";
        Logger::warn("NTP sync failed", TAG);
        return;
    }

    _lastSync = now;
    _lastOk = true;
    _attempts = 0;
    DisplayManager::applyConfiguredBrightness();
    DisplayManager::invalidateWeather();
    std::array<char, STATUS_BUFFER_SIZE> buf;
    struct tm* tm_info = localtime(&now);
    if (tm_info == nullptr) { _lastStatus = "synced"; return; }
    snprintf(buf.data(), buf.size(), "Synced: %04d-%02d-%02d %02d:%02d:%02d", tm_info->tm_year + TM_YEAR_BASE,
             tm_info->tm_mon + 1, tm_info->tm_mday, tm_info->tm_hour, tm_info->tm_min, tm_info->tm_sec);
    _lastStatus = buf.data();
    Logger::info(_lastStatus.c_str(), TAG);
}

/**
 * @brief Check if the last sync was successful
 *
 * @return true if last sync was successful or false otherwise
 */
auto NTPClient::lastSyncOk() const -> bool { return _lastOk; }

/**
 * @brief Get the time of the last successful sync
 *
 * @return time_t of the last sync
 */
auto NTPClient::lastSyncTime() const -> time_t { return _lastSync; }

/**
 * @brief Get the last sync status message
 *
 * @return String containing the last status
 */
auto NTPClient::lastStatus() const -> String { return _lastStatus; }
