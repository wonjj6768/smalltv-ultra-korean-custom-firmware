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

#ifndef NTP_CLIENT_H
#define NTP_CLIENT_H

#include <Arduino.h>

class NTPClient {
   public:
    NTPClient();
    void begin(uint32_t syncIntervalSeconds = 3600, uint8_t maxRetries = 3);
    void loop();
    void applyConfiguration();
    void configurationChanged();
    bool syncNow();

    bool lastSyncOk() const;
    time_t lastSyncTime() const;
    String lastStatus() const;
    bool isSyncing() const { return _syncInProgress; }

   private:
    uint32_t _syncIntervalSeconds = 3600;
    uint8_t _maxRetries = 3;
    time_t _lastSync = 0;
    bool _lastOk = false;
    String _lastStatus = "never synced";
    unsigned long _nextSyncAttemptMs = 0;
    unsigned long _syncStartedMs = 0;
    bool _syncInProgress = false;
    bool _wasConnected = false;
    uint8_t _attempts = 0;
    volatile uint32_t _syncNotifications = 0;
    uint32_t _handledNotifications = 0;
    char _serverName[254] = {};
    void startSync();
    void pollSync();
    void finishSync(bool ok, time_t now = 0);
};

#endif  // NTP_CLIENT_H
