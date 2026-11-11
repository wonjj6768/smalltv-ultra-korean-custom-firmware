// SPDX-License-Identifier: GPL-3.0-or-later
#include <Arduino.h>
#include <ArduinoJson.h>
#include <Schedule.h>
#include <flash_hal.h>
#include <Logger.h>
#include <LittleFS.h>
#include "config/ConfigManager.h"
#include "config/PersonalWiFi.h"
#include "display/DisplayManager.h"
#include "generated/ota_assets.h"
#include "runtime/SystemHealth.h"
#include "update/EspUpdateBackend.h"
#include "update/OtaManager.h"
#include "web/Api.h"
#include "web/Webserver.h"

extern ConfigManager configManager;
using namespace FirmwareUpdate;

namespace {
EspUpdateBackend backend;
OtaSession session(backend);
Webserver* owner = nullptr;
unsigned requestFiles = 0;
bool displaySuppressed = false;
bool timeoutRequested = false;
bool guardRegistered = false;
String requestError;
uint32_t lastProgressMs = 0;

String statusMessage() {
    if (session.state() == State::Committed) return F("Image verified; reboot pending");
    if (requestError.length()) return requestError;
    if (session.error() == Error::None) {
        if (session.state() == State::Receiving) return F("Uploading");
        if (session.state() == State::Validated) return F("Image received; validating request");
        return F("Idle");
    }
    if (backend.message().length() && (session.error() == Error::Begin || session.error() == Error::Write || session.error() == Error::Commit))
        return backend.message();
    switch (session.error()) {
        case Error::Metadata: return F("File size and MD5 are required for LittleFS. Use /legacyupdate");
        case Error::Space: return F("Not enough staging space. Existing firmware and filesystem were kept");
        case Error::Format:
            if (PersonalWiFi::enabled && session.kind() == Kind::Firmware) return F("Choose your personal firmware.bin to keep fixed Wi-Fi");
            return F("Wrong image type. Use firmware.bin or compressed littlefs.bin.gz");
        case Error::Length: return F("Image length mismatch or incomplete upload");
        case Error::Checksum: return F("Firmware CRC mismatch; installation was not queued");
        case Error::Timeout: return F("Upload timed out; installation was not queued");
        case Error::Cancelled: return F("Upload cancelled; installation was not queued");
        case Error::MultipleFiles: return F("Upload exactly one image per request");
        case Error::NoFile: return F("No complete update file received");
        default: return F("Update failed; installation was not queued");
    }
}
int errorCode() {
    if (session.state() == State::Committed) return 409;
    switch (session.error()) {
        case Error::Space: return 507;
        case Error::Format: return 415;
        case Error::Checksum: return 422;
        case Error::Timeout: return 408;
        case Error::Begin: case Error::Write: case Error::Commit: return 500;
        default: return 400;
    }
}
void sendJson(Webserver* server, int code, JsonDocument& document) {
    String body; serializeJson(document, body);
    setCorsHeaders(server);
    server->raw().sendHeader("Cache-Control", "no-store");
    server->raw().send(code, "application/json", body);
}
void restoreDisplay() {
    if (!session.busy() && displaySuppressed) {
        displaySuppressed = false;
        DisplayManager::setUpdateActive(false);
        DisplayManager::pauseClock(5000);
        DisplayManager::drawTextWrapped(15, 80, F("업데이트 중단"), 2, LCD_WHITE, LCD_BLACK, true);
    }
}
bool parseSize(const String& value, size_t& size) {
    if (!value.length() || value.length() > 10) return false;
    uint32_t total = 0;
    for (size_t i = 0; i < value.length(); ++i) {
        const char c = value.charAt(i);
        if (c < '0' || c > '9' || total > (UINT32_MAX - static_cast<uint32_t>(c - '0')) / 10) return false;
        total = total * 10 + static_cast<uint32_t>(c - '0');
    }
    size = total; return total != 0;
}
void startGuard() {
    if (guardRegistered) return;
    guardRegistered = schedule_recurrent_function_us([]() {
        if (!session.busy() || session.state() == State::Committed) { guardRegistered = false; return false; }
        if (backend.committing()) return true;
        if (session.expired(millis())) {
            // Recurrent callbacks may run inside Update.write(). Never free its
            // buffer here. Closing TCP makes the parser invoke ABORT in order.
            timeoutRequested = true;
            // WiFiClient::abort() in core 3.1.2 calls flush(), which can yield.
            // Dropping this reference closes the parser's socket without flush.
            if (owner) owner->raw().client() = WiFiClient();
            guardRegistered = false; return false;
        }
        return true;
    }, 100000);
    if (!guardRegistered) { requestError = F("Could not start upload timeout guard"); session.cancel(Error::Begin); }
}
void startUpload(Webserver* server, HTTPUpload& upload, int mode) {
    owner = server;
    ++requestFiles;
    if (session.state() == State::Committed) { requestError = F("A verified update is waiting to reboot"); return; }
    if (requestFiles != 1) { session.cancel(Error::MultipleFiles); restoreDisplay(); return; }
    requestError = ""; timeoutRequested = false; lastProgressMs = 0;
    String filename = upload.filename; filename.toLowerCase();
    if (!filename.endsWith(".bin") && !filename.endsWith(".bin.gz")) {
        requestError = F("Choose a .bin or .bin.gz update image"); session.cancel(Error::Format); return;
    }
    if (mode == U_FLASH && filename.indexOf("bridge") >= 0) {
        requestError = F("Bridge firmware is only for migration from stock firmware"); session.cancel(Error::Format); return;
    }
    size_t expected = 0;
    const String declared = server->raw().header("X-Update-Size");
    if (declared.length() && !parseSize(declared, expected)) { session.cancel(Error::Metadata); return; }
    const String md5 = server->raw().header("X-Update-MD5");
    const Kind kind = mode == U_FS ? Kind::FilesystemGzip : Kind::Firmware;
    DisplayManager::setUpdateActive(true); displaySuppressed = true;
    if (!session.begin(kind, stagingCapacity(), expected, md5.c_str(), FS_PHYS_SIZE, millis(),
                       kind == Kind::Firmware ? PersonalWiFi::imageMarker() : nullptr)) { restoreDisplay(); return; }
    if (kind == Kind::FilesystemGzip && !configManager.backupForFilesystemUpdate()) {
        requestError = F("Could not preserve settings; existing filesystem was kept");
        session.cancel(Error::Begin); restoreDisplay(); return;
    }
    startGuard();
    if (!session.busy()) { restoreDisplay(); return; }
    DisplayManager::clearScreen();
    DisplayManager::drawTextWrapped(15, 70, F("업로드 중..."), 2, LCD_WHITE, LCD_BLACK, true);
    DisplayManager::drawLoadingBar(0, 110);
}
}  // namespace

bool isOtaUpdateActive() { return session.busy(); }
bool isOtaRebootPending() { return session.restartPending(); }

void handleOtaUpload(Webserver* server, int mode) {
    auto& upload = server->raw().upload();
    switch (upload.status) {
        case UPLOAD_FILE_START: startUpload(server, upload, mode); break;
        case UPLOAD_FILE_WRITE:
            if (requestFiles != 1 || session.state() != State::Receiving) break;
            if (timeoutRequested) { session.cancel(Error::Timeout); break; }
            if (session.write(upload.buf, upload.currentSize, millis()) && Timing::elapsed(millis(), lastProgressMs) >= 250) {
                const float progress = session.total() ? static_cast<float>(session.bytes()) / session.total() : 0;
                DisplayManager::drawLoadingBar(std::min(0.95F, progress * 0.95F), 110);
                lastProgressMs = millis();
            }
            break;
        case UPLOAD_FILE_END:
            if (requestFiles == 1 && session.state() == State::Receiving) session.fileEnd(upload.totalSize, millis());
            break;
        case UPLOAD_FILE_ABORTED:
            session.cancel(timeoutRequested ? Error::Timeout : Error::Cancelled);
            requestFiles = 0; restoreDisplay(); break;
        default: break;
    }
    restoreDisplay();
}

void handleOtaFinished(Webserver* server) {
    bool ok = false;
    if (requestFiles == 1 && session.state() == State::Validated) ok = session.finishRequest(millis());
    else if (session.state() != State::Committed && session.state() != State::Failed) session.cancel(Error::NoFile);
    JsonDocument doc;
    doc["status"] = ok ? "ok" : "error";
    doc["message"] = statusMessage();
    doc["bytesWritten"] = session.bytes();
    doc["mode"] = session.kind() == Kind::FilesystemGzip ? "filesystem" : "firmware";
    doc["rebootPending"] = ok || session.restartPending();
    doc["settingsPreserved"] = ok && session.kind() == Kind::FilesystemGzip;
    server->raw().sendHeader("Connection", "close");
    sendJson(server, ok ? 200 : errorCode(), doc);
    requestFiles = 0;
    if (ok) {
        DisplayManager::drawLoadingBar(1, 110);
        DisplayManager::drawTextWrapped(15, 70, F("검증 완료 · 재부팅"), 2, LCD_WHITE, LCD_BLACK, true);
        session.scheduleRestart(millis());
    } else restoreDisplay();
}

void handleOtaStatus(Webserver* server) {
    JsonDocument doc;
    doc["inProgress"] = session.busy(); doc["bytesWritten"] = session.bytes();
    doc["totalBytes"] = session.total(); doc["capacityBytes"] = session.capacity();
    doc["mode"] = session.kind() == Kind::FilesystemGzip ? "filesystem" : "firmware";
    doc["error"] = session.state() == State::Failed; doc["message"] = statusMessage();
    doc["rebootPending"] = session.restartPending();
    sendJson(server, 200, doc);
}

void handleOtaCancel(Webserver* server) {
    const bool pending = session.state() == State::Committed;
    if (!pending && session.busy()) session.cancel();
    restoreDisplay();
    JsonDocument doc;
    doc["status"] = pending ? "error" : "ok";
    doc["message"] = pending ? F("Image already verified; reboot cannot be cancelled") : F("No update is queued");
    doc["rebootPending"] = session.restartPending();
    sendJson(server, pending ? 409 : 200, doc);
}

void serviceOtaUpdate() {
    if (session.expired(millis())) { session.cancel(Error::Timeout); restoreDisplay(); }
    if (session.restartDue(millis())) ESP.restart();
}

void registerOtaRecoveryRoutes(Webserver* server) {
    owner = server;
    auto recovery = [server]() {
        server->raw().sendHeader("Cache-Control", "no-store");
        server->raw().send_P(200, "text/html; charset=utf-8", OTA_RECOVERY_HTML);
    };
    server->raw().on("/legacyupdate", HTTP_GET, recovery);
    server->raw().on("/recovery", HTTP_GET, recovery);
    // Old LittleFS pages cannot prepare atomic gzip updates. After firmware
    // migration, keep their normal URL working with the embedded client.
    if (!LittleFS.exists("/web/js/otaIntegrity.js"))
        server->raw().on("/update.html", HTTP_GET, recovery);
    server->raw().on("/ota-runtime.js", HTTP_GET, [server]() {
        server->raw().sendHeader("Cache-Control", "no-store");
        server->raw().send_P(200, "application/javascript", OTA_RUNTIME_JS);
    });
    server->raw().on("/ota-upload.js", HTTP_GET, [server]() {
        server->raw().sendHeader("Cache-Control", "no-store");
        server->raw().send_P(200, "application/javascript", OTA_UPLOAD_JS);
    });
    server->raw().on("/api/v1/ota/capabilities", HTTP_GET, [server]() {
        JsonDocument doc;
        doc["protocol"] = 2; doc["atomicFilesystem"] = true;
        doc["personalWifi"] = PersonalWiFi::enabled;
        if (PersonalWiFi::enabled) doc["requiredImageMarker"] = PersonalWiFi::imageMarker();
        doc["capacityBytes"] = stagingCapacity(); doc["filesystemBytes"] = FS_PHYS_SIZE;
        doc["filesystemBlockBytes"] = FS_PHYS_BLOCK;
        doc["firmwareCrc8266"] = true; doc["bootId"] = SystemHealth::bootId();
        doc["rebootPending"] = session.restartPending();
        sendJson(server, 200, doc);
    });
}
