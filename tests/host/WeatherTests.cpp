#include "TestSupport.h"
#include <vector>
#define time test_time
#include "../../src/weather/WeatherClient.cpp"
#undef time

ConfigManager configManager;
bool WiFiManager::isConnected() { return WiFi.online; }

class MemoryClient : public Client {
   public:
    explicit MemoryClient(std::string bytes) : bytes(std::move(bytes)) {}
    int available() override {
        if (offset >= bytes.size()) return 0;
        return bodyAt && offset >= bodyAt && byteInterval && g_simMs - lastByte < byteInterval ? 0 : 1;
    }
    int read() override {
        if (!available()) return -1;
        lastByte = g_simMs;
        return static_cast<unsigned char>(bytes[offset++]);
    }
    bool connected() override { return keepOpen || offset < bytes.size(); }
    std::string bytes;
    size_t offset = 0;
    bool keepOpen = false;
    size_t bodyAt = 0;
    uint64_t byteInterval = 0;
    uint64_t lastByte = 0;
};

static std::string http(const std::string& body) {
    return "HTTP/1.0 200 OK\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body;
}
static std::string envelope(const std::string& items) {
    return "{\"response\":{\"header\":{\"resultCode\":\"00\",\"resultMsg\":\"NORMAL_SERVICE\"},"
           "\"body\":{\"items\":{\"item\":[" + items + "]}}}}";
}
static std::string item(const std::string& category, const std::string& value, const std::string& date = "20261111",
                        const std::string& hour = "1500") {
    return "{\"category\" : \"" + category + "\",\"fcstDate\":\"" + date + "\",\"fcstTime\":\"" + hour +
           "\",\"fcstValue\":\"" + value + "\"}";
}
static bool high(const std::string& body, float& temperature, String& date) {
    MemoryClient client(http(body));
    BoundedHttpReader response(client, serviceWatchdog);
    return response.begin() && parseKmaDailyHighStream(response, "20261111", temperature, date);
}

static void parserTests() {
    float temperature = 77;
    String date = "old";
    CHECK(high(envelope(item("TMX", "-5.4")), temperature, date));
    CHECK(std::fabs(temperature + 5.4F) < 0.001F && date == "20261111");
    CHECK(!high(envelope(item("TMP", "21")), temperature, date));
    CHECK(!high(envelope(item("TMX", "22", "20261112")), temperature, date));
    for (const char* invalid : {"-999", "-9999", "-", "", "null", "NaN", "inf", "61", "-81", "12junk"}) {
        CHECK(!high(envelope(item("TMX", invalid)), temperature, date));
    }
    const std::string valid = envelope(item("TMX", "22.5"));
    CHECK(!high(valid.substr(0, valid.size() - 1), temperature, date));
    CHECK(!high("{\"response\":{\"header\":{\"resultCode\":\"03\"},\"item\":" + item("TMX", "25") + "}}", temperature, date));
    CHECK(high(envelope(item("TMP", "35") + "," + item("TMX", "23")), temperature, date));
    CHECK(temperature == 23);

    MemoryClient current(http(envelope("{\"category\":\"T1H\",\"obsrValue\":\"-12.3\"}")));
    BoundedHttpReader response(current, serviceWatchdog);
    float rain, humidity;
    int pty;
    CHECK(response.begin() && parseKmaCurrentStream(response, temperature, rain, humidity, pty));
    CHECK(std::fabs(temperature + 12.3F) < 0.001F);
    MemoryClient missing(http(envelope("{\"category\":\"RN1\",\"obsrValue\":\"0\"}")));
    BoundedHttpReader noTemperature(missing, serviceWatchdog);
    CHECK(noTemperature.begin() && !parseKmaCurrentStream(noTemperature, temperature, rain, humidity, pty));

    MemoryClient forecast(http(envelope(item("SKY", "1") + "," + item("T1H", "-6"))));
    BoundedHttpReader fcst(forecast, serviceWatchdog);
    std::array<WeatherClient::ForecastEntry, KMA_FORECAST_BUFFER_COUNT> entries{};
    CHECK(fcst.begin() && parseKmaForecastStream(fcst, entries));
    CHECK(entries[0].hasTemperature && entries[0].temperature == -6);

    for (int hour = 3; hour < 24; ++hour) {
        std::tm now{}; now.tm_year = 126; now.tm_mon = 10; now.tm_mday = 11; now.tm_hour = hour;
        const auto base = latestKmaVilageBaseTm(now);
        CHECK(base.tm_hour == 2 && formatKstDate(base) == "20261111");
    }
    std::tm newYear{}; newYear.tm_year = 127; newYear.tm_mday = 1; newYear.tm_hour = 1;
    const auto previous = latestKmaVilageBaseTm(newYear);
    CHECK(formatKstDate(previous) == "20261231" && previous.tm_hour == 23);
}

static void httpTests() {
    for (const std::string& bad : {
        std::string("HTTP/1.1 2000\r\n\r\n"),
        std::string("HTTP/1.0 200 OK\r\nContent-Length: 70000\r\n\r\n"),
        std::string("HTTP/1.0 200 OK\r\nContent-Length: -1\r\n\r\n"),
        std::string("HTTP/1.0 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n"),
        "HTTP/1.0 200 OK\r\nX-Long: " + std::string(300, 'x') + "\r\n\r\n"}) {
        MemoryClient client(bad); BoundedHttpReader response(client, serviceWatchdog);
        CHECK(!response.begin());
    }
    MemoryClient truncated("HTTP/1.0 200 OK\r\nContent-Length: 10\r\n\r\n{}");
    BoundedHttpReader shortBody(truncated, serviceWatchdog);
    CHECK(shortBody.begin()); while (shortBody.read() >= 0) {}
    CHECK(!shortBody.complete());
    MemoryClient stalled("HTTP/1.0 200 OK\r\n\r\n"); stalled.keepOpen = true;
    BoundedHttpReader idle(stalled, serviceWatchdog);
    CHECK(idle.begin()); const uint32_t started = millis();
    CHECK(idle.read() < 0 && !idle.complete());
    CHECK(Timing::elapsed(millis(), started) <= BoundedHttpReader::IDLE_TIMEOUT_MS + 2);
    MemoryClient trickle(http(std::string(100, 'x')));
    trickle.bodyAt = trickle.bytes.find("\r\n\r\n") + 4;
    trickle.byteInterval = 1000;
    const uint32_t trickleStart = millis();
    BoundedHttpReader limited(trickle, serviceWatchdog);
    CHECK(limited.begin()); while (limited.read() >= 0) {}
    CHECK(!limited.complete());
    CHECK(Timing::elapsed(millis(), trickleStart) <= BoundedHttpReader::TOTAL_TIMEOUT_MS + 2);
    MemoryClient unknown("HTTP/1.0 200 OK\r\n\r\n{}");
    BoundedHttpReader closeDelimited(unknown, serviceWatchdog);
    CHECK(closeDelimited.begin()); while (closeDelimited.read() >= 0) {}
    CHECK(closeDelimited.complete());
}

static unsigned highRequests = 0;
static std::string weatherResponse(const std::string& request) {
    const auto now = kstNowTm();
    const std::string today = formatKstDate(now).c_str();
    if (request.find("getUltraSrtNcst?") != std::string::npos) {
        return http(envelope("{\"category\":\"T1H\",\"obsrValue\":\"-3.5\"},"
                             "{\"category\":\"REH\",\"obsrValue\":\"55\"}"));
    }
    if (request.find("getVilageFcst?") != std::string::npos) {
        ++highRequests;
        return http(envelope(item("TMX", "8", today)));
    }
    std::string items;
    for (int i = 1; i <= 6; ++i) {
        const time_t next = test_time(nullptr) + 9 * 3600 + i * 3600;
        const auto info = *gmtime(&next);
        char hour[8]; strftime(hour, sizeof(hour), "%H00", &info);
        if (!items.empty()) items += ',';
        items += item("T1H", "-2", formatKstDate(info).c_str(), hour);
    }
    return http(envelope(items));
}

static void lifecycleTests() {
    g_simMs = 0;
    setUtc(utc(2026, 11, 11, 6));  // 15:00 KST
    WiFiClient::provider = weatherResponse;
    WeatherClient weather;
    weather.begin();
    for (int i = 0; i < 6; ++i) { weather.loop(); delay(1000); }
    CHECK(weather.getSnapshot().hasData && weather.getSnapshot().hasTodayHighTemperature);
    CHECK(weather.getSnapshot().todayHighTemperature == 8 && highRequests == 1);
    weather.requestRefresh();
    for (int i = 0; i < 6; ++i) { weather.loop(); delay(1000); }
    CHECK(highRequests == 1);  // Cached whole-day TMX, not repeated hourly.

    WiFi.online = false;
    setUtc(utc(2026, 11, 11, 15));  // Midnight KST
    weather.loop();
    CHECK(!weather.getSnapshot().hasTodayHighTemperature);
    CHECK(weather.getSnapshot().todayHighDate.isEmpty());
    WiFi.online = true;
    configManager.gridX = 61;
    weather.configurationChanged();
    CHECK(!weather.getSnapshot().hasData);
    for (int i = 0; i < 40; ++i) { weather.loop(); delay(1000); }
    CHECK(weather.getSnapshot().hasData);

    const auto requestsBefore = WiFiClient::requests;
    ESP.heap = 5000;
    weather.requestRefresh();
    weather.loop();
    CHECK(WiFiClient::requests == requestsBefore);
    ESP.heap = 24000;

    // Exercise real scheduling, JSON parsing, caches, disconnect recovery and
    // millis wrap without waiting 65 wall-clock days. This is not a thermal soak.
    for (unsigned minute = 0; minute < 65 * 24 * 60; ++minute) {
        WiFi.online = minute % 1440 >= 10;  // Ten-minute router outage every day.
        weather.loop();
        CHECK(WiFiClient::active == 0);
        delay(60000);
    }
    CHECK(g_simMs > UINT32_MAX);
    CHECK(weather.successfulRefreshes() > 1000);
    CHECK(highRequests < 200);
    CHECK(WiFiClient::maxActive == 1);
    std::printf("  simulated 65 days: %u successful refreshes, %u TMX requests, max %u live client\n",
                weather.successfulRefreshes(), highRequests, WiFiClient::maxActive);
}

static void tests() { parserTests(); httpTests(); lifecycleTests(); }
int main() { return runTests(tests, "weather/HTTP/lifecycle"); }
