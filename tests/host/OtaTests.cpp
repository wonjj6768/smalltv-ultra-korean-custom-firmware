#include "TestSupport.h"
#include "update/OtaSession.h"
#include <vector>
using namespace FirmwareUpdate;

static uint32_t referenceCrc(const std::vector<uint8_t>& image) {
    uint32_t crc = UINT32_MAX;
    for (size_t offset = 0; offset < image.size(); ++offset) {
        uint8_t value = offset >= 4112 && offset < 4120 ? 0 : image[offset];
        for (int bit = 7; bit >= 0; --bit) {
            const bool high = (crc >> 31) != ((value >> bit) & 1);
            crc <<= 1;
            if (high) crc ^= 0x04c11db7;
        }
    }
    return crc;
}
static void store32(std::vector<uint8_t>& image, size_t offset, uint32_t value) {
    for (size_t i = 0; i < 4; ++i) image[offset + i] = static_cast<uint8_t>(value >> (8 * i));
}
static std::vector<uint8_t> firmware(size_t length = 6208) {
    std::vector<uint8_t> image(length);
    uint32_t random = 1234567;
    for (auto& byte : image) { random ^= random << 13; random ^= random >> 17; random ^= random << 5; byte = random; }
    image[0] = image[4096] = 0xe9; image[1] = 2; image[4097] = 5;
    store32(image, 4112, static_cast<uint32_t>(length));
    store32(image, 4116, referenceCrc(image));
    return image;
}
static std::vector<uint8_t> gzipFixture(uint32_t expanded = 2072576) {
    std::vector<uint8_t> image(2049, 0x3f);
    image[0] = 0x1f; image[1] = 0x8b; image[2] = 8; image[3] = 0;
    store32(image, image.size() - 4, expanded);
    return image;
}
struct FakeBackend : Backend {
    bool beginOk = true, commitOk = true;
    unsigned commits = 0, aborts = 0;
    size_t capacity = 0, failAt = SIZE_MAX;
    std::vector<uint8_t> received;
    bool begin(size_t size, Kind, const char*) override { capacity = size; received.clear(); return beginOk; }
    size_t write(const uint8_t* data, size_t length) override {
        if (received.size() + length > failAt) return 0;
        received.insert(received.end(), data, data + length); return length;
    }
    bool commit() override { ++commits; return commitOk; }
    void abort() override { ++aborts; CHECK(received.size() < capacity); }
};
static bool send(OtaSession& ota, const std::vector<uint8_t>& image, size_t chunk = 1436) {
    for (size_t offset = 0; offset < image.size(); offset += chunk) {
        const size_t count = std::min(chunk, image.size() - offset);
        if (!ota.write(image.data() + offset, count, millis())) return false;
        delay(1);
    }
    return ota.fileEnd(image.size(), millis());
}
static void tests() {
    uint32_t crc = UINT32_MAX;
    for (char byte : std::string("123456789")) crc = crc8266Byte(crc, byte);
    CHECK(crc == 0x0376e6e7);
    const auto image = firmware();
    // Personal images must carry the marker, including when split across writes.
    for (const char* marker : {"SMALLTV_PERSONAL_WIFI_V1", "ababac", "aaaaaaaaab"}) {
        for (size_t offset : {4200U, 4291U, 6190U}) {
            auto personal = image;
            const size_t position = std::min(offset, personal.size() - std::strlen(marker));
            std::memcpy(personal.data() + position, marker, std::strlen(marker));
            store32(personal, 4116, referenceCrc(personal));
            for (size_t chunk : {1U, 3U, 127U, 1436U}) {
                FakeBackend backend; OtaSession ota(backend);
                CHECK(ota.begin(Kind::Firmware, 16384, personal.size(), nullptr, 0, millis(), marker));
                CHECK(send(ota, personal, chunk) && ota.finishRequest(millis()));
            }
        }
        FakeBackend backend; OtaSession ota(backend);
        CHECK(ota.begin(Kind::Firmware, 16384, image.size(), nullptr, 0, millis(), marker));
        CHECK(!send(ota, image) && ota.error() == Error::Format && backend.commits == 0);
    }
    for (size_t chunk : {1, 3, 127, 1436, 4096, 6208}) {
        FakeBackend backend; OtaSession ota(backend);
        CHECK(ota.begin(Kind::Firmware, 16384, image.size(), nullptr, 2072576, millis()));
        CHECK(send(ota, image, chunk));
        CHECK(backend.commits == 0 && ota.state() == State::Validated);
        CHECK(ota.finishRequest(millis()) && backend.commits == 1);
        ota.scheduleRestart(millis());
        CHECK(!ota.restartDue(millis())); delay(1500); CHECK(ota.restartDue(millis()));
        ota.cancel(); CHECK(ota.restartPending() && ota.state() == State::Committed);
        CHECK(!ota.begin(Kind::Firmware, 16384, image.size(), nullptr, 0, millis()));
    }
    for (size_t cut : {0, 1, 4095, 4119, 6207}) {
        FakeBackend backend; OtaSession ota(backend);
        CHECK(ota.begin(Kind::Firmware, 16384, image.size(), nullptr, 0, millis()));
        CHECK(ota.write(image.data(), cut, millis()));
        CHECK(!ota.fileEnd(cut, millis()));
        CHECK(!ota.finishRequest(millis()) && backend.commits == 0 && backend.aborts == 1);
    }
    for (size_t damaged : {0, 4096, 4112, 4116, 5000, 6207}) {
        auto corrupt = image; corrupt[damaged] ^= 1;
        FakeBackend backend; OtaSession ota(backend);
        CHECK(ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis()));
        const bool accepted = send(ota, corrupt);
        CHECK(!accepted && !ota.finishRequest(millis()) && backend.commits == 0);
    }
    {
        FakeBackend backend; OtaSession ota(backend);
        CHECK(ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis()));
        CHECK(send(ota, image));
        ota.cancel(Error::MultipleFiles);
        CHECK(backend.commits == 0 && backend.aborts == 1);
        CHECK(!ota.finishRequest(millis()));
        CHECK(ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis()));
        CHECK(send(ota, image)); ota.cancel(); // Exact-length abort must not commit.
        CHECK(backend.commits == 0 && backend.aborts == 2);
    }
    {
        FakeBackend backend; OtaSession ota(backend);
        backend.beginOk = false;
        CHECK(!ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis()));
        backend.beginOk = true; backend.failAt = 100;
        CHECK(ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis()));
        CHECK(!send(ota, image) && ota.error() == Error::Write && backend.aborts == 1);
        backend.failAt = SIZE_MAX; backend.commitOk = false;
        CHECK(ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis())); CHECK(send(ota, image));
        CHECK(!ota.finishRequest(millis()) && !ota.restartPending());
    }
    {
        FakeBackend backend; OtaSession ota(backend);
        CHECK(!ota.begin(Kind::Firmware, 0, 0, nullptr, 0, millis()));
        CHECK(!ota.begin(Kind::Firmware, 4096, 0, nullptr, 0, millis()));
        CHECK(!ota.begin(Kind::Firmware, image.size(), image.size(), nullptr, 0, millis()));
        CHECK(!ota.begin(Kind::FilesystemGzip, 16384, 2049, nullptr, 2072576, millis()));
        CHECK(!ota.begin(Kind::FilesystemGzip, 16384, 0, "d41d8cd98f00b204e9800998ecf8427e", 2072576, millis()));
        const auto gzip = gzipFixture();
        CHECK(ota.begin(Kind::FilesystemGzip, 16384, gzip.size(), "d41d8cd98f00b204e9800998ecf8427e", 2072576, millis()));
        CHECK(send(ota, gzip, 3) && ota.finishRequest(millis()));
    }
    {
        FakeBackend backend; OtaSession ota(backend);
        CHECK(ota.begin(Kind::FilesystemGzip, 16384, 2049, "d41d8cd98f00b204e9800998ecf8427e", 2072576, millis()));
        CHECK(!send(ota, gzipFixture(1048576)) && backend.commits == 0);
    }
    {
        g_simMs = UINT32_MAX - 5000ULL;
        FakeBackend backend; OtaSession ota(backend);
        CHECK(ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis()));
        delay(15000);
        CHECK(ota.expired(millis()));
        CHECK(!ota.write(image.data(), 1, millis()) && ota.error() == Error::Timeout);
        CHECK(ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis()));
        for (unsigned i = 0; i < 31; ++i) { delay(10000); if (!ota.write(image.data() + i, 1, millis())) break; }
        CHECK(ota.error() == Error::Timeout && backend.commits == 0);
        CHECK(ota.begin(Kind::Firmware, 16384, 0, nullptr, 0, millis()));
        CHECK(send(ota, image) && ota.finishRequest(millis()));
        g_simMs = UINT32_MAX - 1000ULL; ota.scheduleRestart(millis());
        delay(1000); CHECK(!ota.restartDue(millis())); delay(500); CHECK(ota.restartDue(millis()));
    }
}
int main() { return runTests(tests, "OTA image/transaction/failure/rollover"); }
