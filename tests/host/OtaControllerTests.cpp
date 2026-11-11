#include "TestSupport.h"
#include "../../src/update/OtaManager.cpp"
#include <new>
#include <vector>

ConfigManager configManager;

static std::vector<uint8_t> image() {
    std::vector<uint8_t> bytes(6208, 0x37);
    bytes[0] = bytes[4096] = 0xe9; bytes[1] = bytes[4097] = 2; bytes[2] = 2;
    auto store = [&](size_t offset, uint32_t value) {
        for (size_t i = 0; i < 4; ++i) bytes[offset+i] = value >> (8*i);
    };
    store(4112, bytes.size()); store(4116, 0);
    uint32_t crc = UINT32_MAX;
    for (size_t i = 0; i < bytes.size(); ++i) crc = Crc32::updateByte(crc, i >= 4112 && i < 4120 ? 0 : bytes[i]);
    store(4116, crc); return bytes;
}
static void resetController(Webserver& server, bool legacyFilesystem = false) {
    session.cancel(); backend.abort();
    session.~OtaSession(); new (&session) OtaSession(backend);
    Update = TestUpdater(); testRecurrent.clear(); testScheduleFails = false;
    requestFiles = 0; timeoutRequested = guardRegistered = displaySuppressed = false; requestError = "";
    DisplayManager::active = false; configManager.backupOk = true;
    ESP.failReadAt = SIZE_MAX; ESP.readDelay = 0; ESP.onRead = nullptr; ESP.restarts = 0;
    eboot_command_clear(); server = Webserver(); LittleFS.modernUpdater = !legacyFilesystem;
    registerOtaRecoveryRoutes(&server);
}
static void start(Webserver& server, const char* filename = "firmware.bin", int mode = U_FLASH) {
    auto& upload = server.raw().upload(); upload.filename = filename; upload.status = UPLOAD_FILE_START;
    server.raw().connection.connected = true; handleOtaUpload(&server, mode);
}
static void sendFile(Webserver& server, const std::vector<uint8_t>& bytes, int mode = U_FLASH) {
    auto& upload = server.raw().upload();
    for (size_t offset = 0; offset < bytes.size(); offset += sizeof(upload.buf)) {
        upload.status = UPLOAD_FILE_WRITE; upload.currentSize = std::min(sizeof(upload.buf), bytes.size() - offset);
        std::copy_n(bytes.data()+offset, upload.currentSize, upload.buf); handleOtaUpload(&server, mode);
    }
    upload.status = UPLOAD_FILE_END; upload.totalSize = bytes.size(); handleOtaUpload(&server, mode);
}
static JsonDocument response(Webserver& server) {
    JsonDocument doc; CHECK(!deserializeJson(doc, server.raw().body)); return doc;
}
static void tests() {
    Webserver server; const auto bytes = image();
    resetController(server);
    server.raw().routes["/legacyupdate"](); CHECK(server.raw().code == 200 && server.raw().body == OTA_RECOVERY_HTML);
    server.raw().routes["/ota-runtime.js"](); CHECK(server.raw().body == OTA_RUNTIME_JS);
    server.raw().routes["/ota-upload.js"](); CHECK(server.raw().body == OTA_UPLOAD_JS);
    CHECK(server.raw().routes.count("/update.html") == 0);
    server.raw().routes["/api/v1/ota/capabilities"]();
    auto caps = response(server); CHECK(caps["protocol"] == 2 && caps["atomicFilesystem"] == true);

    resetController(server, true);
    server.raw().routes.at("/update.html")();
    CHECK(server.raw().code == 200 && server.raw().body == OTA_RECOVERY_HTML);
    CHECK(server.raw().headers.empty());  // Old clients do not send size/MD5.
    start(server); sendFile(server, bytes); handleOtaFinished(&server);
    CHECK(server.raw().code == 200 && testCommandQueued && Update.commits == 1);
    resetController(server, true);
    start(server, "littlefs.bin", U_FS); handleOtaFinished(&server);
    CHECK(server.raw().code == 400 && !testCommandQueued && !Update.running);
    CHECK(response(server)["message"].as<String>().indexOf("/legacyupdate") >= 0);
    resetController(server);

    // END is not the end of the multipart request. No eboot command is allowed.
    start(server); sendFile(server, bytes);
    CHECK(session.state() == State::Validated && Update.commits == 0 && !testCommandQueued);
    start(server); handleOtaFinished(&server);
    CHECK(server.raw().code == 400 && session.error() == Error::MultipleFiles && !testCommandQueued);
    CHECK(!isOtaUpdateActive() && !DisplayManager::active);

    resetController(server); start(server); sendFile(server, bytes);
    server.raw().upload().status = UPLOAD_FILE_ABORTED; handleOtaUpload(&server, U_FLASH);
    CHECK(!testCommandQueued && Update.commits == 0 && Update.aborts == 1 && !DisplayManager::active);

    for (const char* size : {"0", "-1", "123x", "4294967296", " 6208"}) {
        resetController(server); server.raw().headers["X-Update-Size"] = size; start(server); handleOtaFinished(&server);
        CHECK(server.raw().code == 400 && !Update.running && !testCommandQueued);
    }
    for (const char* name : {"firmware.txt", "bridge-firmware.bin", "other.pdf"}) {
        resetController(server); start(server, name); handleOtaFinished(&server);
        CHECK(server.raw().code == 415 && !Update.running && !testCommandQueued);
    }
    resetController(server); start(server, "littlefs.bin.gz", U_FS); handleOtaFinished(&server);
    CHECK(server.raw().code == 400 && session.error() == Error::Metadata && !DisplayManager::active);
    resetController(server); configManager.backupOk = false;
    server.raw().headers["X-Update-Size"] = "2049"; server.raw().headers["X-Update-MD5"] = "d41d8cd98f00b204e9800998ecf8427e";
    start(server, "littlefs.bin.gz", U_FS); handleOtaFinished(&server);
    CHECK(server.raw().code == 500 && !Update.running && !testCommandQueued && !DisplayManager::active);

    resetController(server); testScheduleFails = true; start(server); handleOtaFinished(&server);
    CHECK(server.raw().code == 500 && !Update.running && !DisplayManager::active);
    resetController(server); start(server); delay(OtaSession::MAX_IDLE_MS); runRecurrent();
    CHECK(timeoutRequested && !server.raw().client().connected && Update.running);
    server.raw().upload().status = UPLOAD_FILE_ABORTED; handleOtaUpload(&server, U_FLASH);
    CHECK(session.error() == Error::Timeout && !Update.running && !DisplayManager::active);
    resetController(server); start(server); delay(OtaSession::MAX_IDLE_MS); serviceOtaUpdate();
    CHECK(!Update.running && !DisplayManager::active && !testCommandQueued);

    resetController(server); start(server); handleOtaCancel(&server);
    CHECK(server.raw().code == 200 && !isOtaUpdateActive() && !DisplayManager::active);
    resetController(server); handleOtaFinished(&server);
    CHECK(server.raw().code == 400 && session.error() == Error::NoFile);
    resetController(server); start(server); sendFile(server, bytes); Update.corruptAt = 5000;
    handleOtaFinished(&server); CHECK(server.raw().code == 500 && !testCommandQueued && !isOtaRebootPending());

    resetController(server); start(server); sendFile(server, bytes); handleOtaFinished(&server);
    CHECK(server.raw().code == 200 && testCommandQueued && isOtaRebootPending());
    auto success = response(server); CHECK(success["status"] == "ok" && success["rebootPending"] == true);
    CHECK(Update.commits == 1); handleOtaCancel(&server);
    CHECK(server.raw().code == 409 && isOtaRebootPending() && testCommandQueued);
    start(server); handleOtaFinished(&server); CHECK(server.raw().code == 409 && testCommandQueued && Update.commits == 1);
    delay(1499); serviceOtaUpdate(); CHECK(ESP.restarts == 0);
    delay(1); serviceOtaUpdate(); CHECK(ESP.restarts == 1);
}
int main() { return runTests(tests, "actual OTA controller/HTTP events/recovery/timeout/reboot"); }
