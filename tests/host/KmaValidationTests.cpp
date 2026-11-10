#include "TestSupport.h"
#include "weather/KmaKeyValidation.h"
#include <vector>

static unsigned serviceCalls = 0;
static void service() { ++serviceCalls; delay(1); }
class ValidationClient : public Client {
   public:
    explicit ValidationClient(std::string data) : bytes(std::move(data)) {}
    int available() override {
        if (endless && offset >= bytes.size()) return 1;
        return offset < bytes.size() && (!interval || offset < bodyAt || Timing::elapsed(millis(), lastByte) >= interval);
    }
    int read() override {
        if (!available()) return -1;
        lastByte = millis();
        return offset < bytes.size() ? static_cast<unsigned char>(bytes[offset++]) : ' ';
    }
    bool connected() override { return keepOpen || endless || offset < bytes.size(); }
    std::string bytes;
    size_t offset = 0, bodyAt = 0;
    uint32_t lastByte = 0, interval = 0;
    bool keepOpen = false, endless = false;
};
static std::string http(const std::string& body, const std::string& status = "200 OK") {
    return "HTTP/1.0 " + status + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}
static KmaKeyValidationResult parse(const std::string& bytes) {
    ValidationClient client(bytes); return readKmaKeyValidation(client, service);
}
static void tests() {
    const std::string good = R"({"response":{"header":{"resultCode":"00","resultMsg":"NORMAL_SERVICE"},"body":{"items":{"item":[{"category":"TMP","fcstValue":"1"}]}}}})";
    auto result = parse(http(good)); CHECK(result.valid && result.httpStatus == 200 && result.resultCode == "00");
    result = parse(http(R"({ "response": { "header" : { "resultCode" : "00", "resultMsg": "정상 \"응답\"" }, "body": {} } })"));
    CHECK(result.valid && result.resultMessage == "정상 \"응답\"");
    result = parse(http(R"({"response":{"header":{"resultCode":"03","resultMsg":"NO_DATA"},"body":{"resultCode":"00"}}})"));
    CHECK(!result.valid && result.resultCode == "03" && result.resultMessage == "NO_DATA");
    result = parse(http("{}", "403 Forbidden")); CHECK(!result.valid && result.httpStatus == 403);
    for (const auto& body : {std::string("<html>broken upstream</html>"), std::string("null"), std::string("[]"),
         good.substr(0, good.size()-1), good + "junk", std::string("{}"),
         std::string(R"({"response":{"header":{"resultCode":"00","resultMsg":"bad\q"}}})")}) {
        CHECK(!parse(http(body)).valid);
    }
    CHECK(parse(http(good + " \r\n\t")).valid);
    CHECK(!parse("HTTP/1.0 2000\r\n\r\n" + good).valid);
    CHECK(!parse("HTTP/1.0 200 OK\r\nContent-Length: 70000\r\n\r\n" + good).valid);
    CHECK(!parse("HTTP/1.0 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n" + good).valid);
    CHECK(!parse("HTTP/1.0 200 OK\r\nContent-Encoding: gzip\r\n\r\n" + good).valid);
    CHECK(!parse("HTTP/1.0 200 OK\r\nContent-Length: 10000\r\n\r\n" + good).valid);
    CHECK(parse("HTTP/1.0 200 OK\r\n\r\n" + good).valid);
    {
        ValidationClient idle("HTTP/1.0 200 OK\r\nContent-Length: 100\r\n\r\n"); idle.keepOpen = true;
        const uint32_t start = millis(); CHECK(!readKmaKeyValidation(idle, service).valid);
        CHECK(Timing::elapsed(millis(), start) <= BoundedHttpReader::IDLE_TIMEOUT_MS + 100);
    }
    {
        ValidationClient trickle(http(good)); trickle.bodyAt = trickle.bytes.find("\r\n\r\n") + 4; trickle.interval = 1000;
        const uint32_t start = millis(); CHECK(!readKmaKeyValidation(trickle, service).valid);
        CHECK(Timing::elapsed(millis(), start) <= BoundedHttpReader::TOTAL_TIMEOUT_MS + 1);
    }
    {
        ValidationClient endless("HTTP/1.0 200 OK\r\n\r\n" + good); endless.endless = true;
        const uint32_t start = millis(); const auto calls = serviceCalls;
        CHECK(!readKmaKeyValidation(endless, service).valid);
        CHECK(Timing::elapsed(millis(), start) <= BoundedHttpReader::TOTAL_TIMEOUT_MS + 1);
        CHECK(serviceCalls > calls + 1000);
    }
    {
        g_simMs = UINT32_MAX - 10ULL;
        CHECK(parse(http(good)).valid); CHECK(g_simMs > UINT32_MAX);
    }
    // The forecast body is parsed/skipped incrementally, not stored in a document.
    std::string rows;
    for (int i = 0; i < 300; ++i) { if (i) rows += ','; rows += R"({"category":"TMP","fcstValue":"1"})"; }
    const std::string large = R"({"response":{"header":{"resultCode":"00"},"body":{"item":[)" + rows + "]}}}";
    // Use a service that yields less time per byte, like the production adapter.
    ValidationClient many(http(large)); CHECK(readKmaKeyValidation(many, [] { ++serviceCalls; }).valid);
}
int main() { return runTests(tests, "KMA key validation/JSON filter/endless HTTP/deadline/rollover"); }
