// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
class Webserver;
void registerOtaRecoveryRoutes(Webserver* webserver);
bool isOtaUpdateActive();
bool isOtaRebootPending();
