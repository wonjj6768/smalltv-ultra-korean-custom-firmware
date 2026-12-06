#include "TestSupport.h"
#include <vector>
#define time test_time
#include "../../src/weather/WeatherClient.cpp"
#undef time
#include "../../src/display/ClockDashboardScene.cpp"

ConfigManager configManager;
bool WiFiManager::isConnected() { return WiFi.online; }

class MemoryClient : public Client {
   public:
    explicit MemoryClient(std::string bytes) : bytes(std::move(bytes)) {}
    int available() override {
        if (g_simMs < responseAvailableMs) return 0;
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
    uint64_t responseAvailableMs = 0;
};

// ESP8266 available() can yield after observing an empty receive buffer. The
// final packet and FIN may arrive during that yield, so connected() is already
// false even though another available() would expose buffered bytes.
class FinalPacketClient : public MemoryClient {
   public:
    FinalPacketClient(std::string bytes, size_t packetAt) : MemoryClient(std::move(bytes)), packetAt(packetAt) {}
    int available() override {
        if (offset == packetAt && !finalPacketDelivered) {
            finalPacketDelivered = true;
            return 0;
        }
        return MemoryClient::available();
    }
    bool connected() override { return !finalPacketDelivered; }
    size_t packetAt;
    bool finalPacketDelivered = false;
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
static bool high(const std::string& body, float& temperature, String& date, const char** failureReason = nullptr) {
    MemoryClient client(http(body));
    BoundedHttpReader response(client, serviceWatchdog);
    return response.begin() && parseKmaDailyHighStream(response, "20261111", temperature, date, failureReason);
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

    const char* reason = "old";
    CHECK(high(valid, temperature, date, &reason) && reason == nullptr);
    CHECK(!high(valid.substr(0, valid.size() - 1), temperature, date, &reason));
    CHECK(std::strcmp(reason, "invalid-json") == 0);
    CHECK(!high("{\"response\":{\"header\":{\"resultCode\":\"03\"}}}", temperature, date, &reason));
    CHECK(std::strcmp(reason, "api-result") == 0);
    CHECK(!high(envelope(item("TMP", "21")), temperature, date, &reason));
    CHECK(std::strcmp(reason, "missing-data") == 0);
    MemoryClient truncated("HTTP/1.0 200 OK\r\nContent-Length: " + std::to_string(valid.size() + 1) + "\r\n\r\n" + valid);
    BoundedHttpReader truncatedResponse(truncated, serviceWatchdog);
    CHECK(truncatedResponse.begin() && !parseKmaDailyHighStream(truncatedResponse, "20261111", temperature, date, &reason));
    CHECK(std::strcmp(reason, "truncated") == 0);

    MemoryClient current(http(envelope("{\"category\":\"T1H\",\"obsrValue\":\"-12.3\"}")));
    BoundedHttpReader response(current, serviceWatchdog);
    float rain, humidity;
    int pty;
    CHECK(response.begin() && parseKmaCurrentStream(response, temperature, rain, humidity, pty, &reason));
    CHECK(reason == nullptr);
    CHECK(std::fabs(temperature + 12.3F) < 0.001F);
    MemoryClient missing(http(envelope("{\"category\":\"RN1\",\"obsrValue\":\"0\"}")));
    BoundedHttpReader noTemperature(missing, serviceWatchdog);
    CHECK(noTemperature.begin() && !parseKmaCurrentStream(noTemperature, temperature, rain, humidity, pty, &reason));
    CHECK(std::strcmp(reason, "missing-data") == 0);

    MemoryClient forecast(http(envelope(item("SKY", "1") + "," + item("T1H", "-6"))));
    BoundedHttpReader fcst(forecast, serviceWatchdog);
    std::array<WeatherClient::ForecastEntry, KMA_FORECAST_BUFFER_COUNT> entries{};
    CHECK(fcst.begin() && parseKmaForecastStream(fcst, entries, &reason));
    CHECK(reason == nullptr);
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

static void numericFieldTests() {
    const auto checkField = [](const std::string& category, const std::string& value, float expected) {
        const std::string observation = "{\"category\":\"" + category + "\",\"obsrValue\":\"" + value + "\"}";
        MemoryClient current(http(envelope("{\"category\":\"T1H\",\"obsrValue\":\"-2.1\"}," + observation)));
        BoundedHttpReader response(current, serviceWatchdog);
        float temperature, rain, humidity;
        int pty;
        CHECK(response.begin() && parseKmaCurrentStream(response, temperature, rain, humidity, pty));
        CHECK(std::fabs(temperature + 2.1F) < 0.001F);
        if (category == "REH") CHECK(humidity == expected);
        if (category == "RN1") CHECK(rain == expected);
        if (category == "PTY") CHECK(pty == static_cast<int>(expected));

        MemoryClient forecast(http(envelope(item("T1H", "-2.1") + ',' + item("SKY", "1") + ',' + item(category, value))));
        BoundedHttpReader stream(forecast, serviceWatchdog);
        std::array<WeatherClient::ForecastEntry, KMA_FORECAST_BUFFER_COUNT> entries{};
        CHECK(stream.begin() && parseKmaForecastStream(stream, entries));
        CHECK(entries[0].hasTemperature && std::fabs(entries[0].temperature + 2.1F) < 0.001F);
        if (category == "REH") CHECK(entries[0].humidity == expected);
        if (category == "RN1") CHECK(entries[0].rain == expected && entries[0].precipitation == expected);
        if (category == "PTY") CHECK(entries[0].weatherCode == mapKmaWeatherCode(1, static_cast<int>(expected)));
    };
    for (const char* value : {"1e30", "NaN", "inf", "-999", "-1", "101", "80junk", "", "80%"})
        checkField("REH", value, -1);
    checkField("REH", "0", 0);
    checkField("REH", "100", 100);
    checkField("REH", " 75.5 ", 75.5F);
    for (const char* value : {"1e30", "NaN", "inf", "-999", "-1", "1001", "30junk", "30~20mm", "30~1001mm"})
        checkField("RN1", value, 0);
    checkField("RN1", "강수없음", 0);
    checkField("RN1", "1.2", 1.2F);
    checkField("RN1", "1.0mm 미만", 1);
    checkField("RN1", "30.0~50.0mm", 30);
    checkField("RN1", "50.0mm 이상", 50);
    checkField("RN1", " 50.0 mm 이상 ", 50);
    for (const char* value : {"1e30", "999999999999999999999", "NaN", "-1", "8", "1junk", ""})
        checkField("PTY", value, 0);
    checkField("PTY", "5", 5);
    checkField("PTY", " 7 ", 7);
}

static void httpTests() {
    const std::string currentBody = envelope("{\"category\":\"T1H\",\"obsrValue\":\"4.4\"}");
    for (const std::string& wire : {http(currentBody), "HTTP/1.0 200 OK\r\n\r\n" + currentBody}) {
        const size_t headerEnd = wire.find("\r\n\r\n") + 4;
        for (const size_t packetAt : {size_t{1}, size_t{10}, headerEnd - 1, headerEnd,
                                     headerEnd + currentBody.size() / 3, wire.size() - 1}) {
            FinalPacketClient client(wire, packetAt);
            BoundedHttpReader response(client, serviceWatchdog);
            float temperature, rain, humidity;
            int pty;
            CHECK(response.begin() && parseKmaCurrentStream(response, temperature, rain, humidity, pty));
            CHECK(client.finalPacketDelivered && response.complete());
            CHECK(response.bodyBytes() == currentBody.size() && std::fabs(temperature - 4.4F) < 0.001F);
        }
    }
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
    CHECK(shortBody.error() == BoundedHttpReader::Error::Truncated);
    MemoryClient stalled("HTTP/1.0 200 OK\r\n\r\n"); stalled.keepOpen = true;
    BoundedHttpReader idle(stalled, serviceWatchdog);
    CHECK(idle.begin()); const uint32_t started = millis();
    CHECK(idle.read() < 0 && !idle.complete());
    CHECK(idle.error() == BoundedHttpReader::Error::IdleTimeout);
    CHECK(Timing::elapsed(millis(), started) <= BoundedHttpReader::IDLE_TIMEOUT_MS + 2);
    MemoryClient trickle(http(std::string(100, 'x')));
    trickle.bodyAt = trickle.bytes.find("\r\n\r\n") + 4;
    trickle.byteInterval = 1000;
    const uint32_t trickleStart = millis();
    BoundedHttpReader limited(trickle, serviceWatchdog);
    CHECK(limited.begin()); while (limited.read() >= 0) {}
    CHECK(!limited.complete());
    CHECK(limited.error() == BoundedHttpReader::Error::TotalTimeout);
    CHECK(Timing::elapsed(millis(), trickleStart) <= BoundedHttpReader::TOTAL_TIMEOUT_MS + 2);
    MemoryClient unknown("HTTP/1.0 200 OK\r\n\r\n{}");
    BoundedHttpReader closeDelimited(unknown, serviceWatchdog);
    CHECK(closeDelimited.begin()); while (closeDelimited.read() >= 0) {}
    CHECK(closeDelimited.complete());

    // Valid KMA responses can take over 1.5s to start (also observed on LAN).
    MemoryClient slowStart(http("{}"));
    slowStart.responseAvailableMs = g_simMs + 6000;
    BoundedHttpReader delayed(slowStart, serviceWatchdog);
    CHECK(delayed.begin());
    while (delayed.read() >= 0) {}
    CHECK(delayed.complete());
    CHECK(delayed.error() == BoundedHttpReader::Error::None && delayed.bodyBytes() == 2 && delayed.elapsedMs() >= 6000);
    MemoryClient silent(""); silent.keepOpen = true;
    BoundedHttpReader silentResponse(silent, serviceWatchdog);
    CHECK(!silentResponse.begin());
    CHECK(silentResponse.error() == BoundedHttpReader::Error::IdleTimeout);
    CHECK(silentResponse.elapsedMs() >= BoundedHttpReader::HEADER_TIMEOUT_MS);
    CHECK(silentResponse.elapsedMs() <= BoundedHttpReader::HEADER_TIMEOUT_MS + 2);
    MemoryClient tooLarge("HTTP/1.0 200 OK\r\n\r\n" + std::string(BoundedHttpReader::MAX_BODY_BYTES + 1, 'x'));
    BoundedHttpReader capped(tooLarge, serviceWatchdog);
    CHECK(capped.begin()); while (capped.read() >= 0) {}
    CHECK(!capped.complete() && capped.error() == BoundedHttpReader::Error::BodyLimit);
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

static void dailyHighRetryTests() {
    g_simMs = 0;
    setUtc(utc(2026, 11, 11, 0, 5)); // 09:05 KST, regular refresh is at 09:50.
    bool highAvailable = false;
    bool currentAvailable = true;
    unsigned currentRequests = 0, forecastRequests = 0, highAttempts = 0;
    WiFiClient::provider = [&](const std::string& request) {
        if (request.find("getVilageFcst?") != std::string::npos) {
            ++highAttempts;
            if (!highAvailable) return http(envelope(item("TMP", "12")));
        } else if (request.find("getUltraSrtNcst?") != std::string::npos) {
            ++currentRequests;
            if (!currentAvailable) return std::string("HTTP/1.0 503 Unavailable\r\nContent-Length: 0\r\n\r\n");
        }
        else ++forecastRequests;
        return weatherResponse(request);
    };
    WeatherClient weather;
    weather.begin(); weather.requestRefresh();
    const auto pump = [](WeatherClient& target) { for (unsigned i = 0; i < 8; ++i) { target.loop(); delay(250); } };
    const auto reset = [&](int minute = 5, uint64_t start = 0) {
        g_simMs = start;
        setUtc(utc(2026, 11, 11, 0, minute));
        highAvailable = false; currentAvailable = true;
        currentRequests = forecastRequests = highAttempts = 0;
        WiFi.online = true; ESP.heap = 24000; ESP.block = 18000;
    };
    pump(weather);
    CHECK(weather.getSnapshot().hasData && !weather.getSnapshot().hasTodayHighTemperature);
    CHECK(highAttempts == 1 && currentRequests == 1 && forecastRequests == 1);
    const auto lastUpdated = weather.getSnapshot().lastUpdated;
    const auto successes = weather.successfulRefreshes();
    highAvailable = true;
    delay(4UL * 60000UL); pump(weather);
    CHECK(highAttempts == 1);
    delay(61000); pump(weather);
    CHECK(weather.getSnapshot().hasTodayHighTemperature);
    CHECK(weather.getSnapshot().todayHighTemperature == 8 && weather.getSnapshot().todayHighDate == "20261111");
    CHECK(highAttempts == 2 && currentRequests == 1 && forecastRequests == 1);
    CHECK(weather.getSnapshot().lastUpdated == lastUpdated && weather.successfulRefreshes() == successes);
    delay(20UL * 60000UL); pump(weather);
    CHECK(highAttempts == 2); // Cancel retries after the fixed daily value arrives.

    reset(51); // Nearly an hour until the next scheduled current/forecast refresh.
    WeatherClient backoff; backoff.begin(); backoff.requestRefresh(); pump(backoff);
    delay(5UL * 60000UL + 1000); pump(backoff); CHECK(highAttempts == 2);
    delay(9UL * 60000UL); pump(backoff); CHECK(highAttempts == 2);
    delay(61000); pump(backoff); CHECK(highAttempts == 3);
    for (int attempt = 4; attempt <= 5; ++attempt) {
        delay(14UL * 60000UL); pump(backoff); CHECK(highAttempts == static_cast<unsigned>(attempt - 1));
        delay(61000); pump(backoff); CHECK(highAttempts == static_cast<unsigned>(attempt));
    }
    CHECK(currentRequests == 1 && forecastRequests == 1); // 5/10/15/15-minute TMX-only backoff.

    reset();
    WeatherClient deferred; deferred.begin(); deferred.requestRefresh(); pump(deferred);
    highAvailable = true; ESP.heap = 5000;
    delay(5UL * 60000UL + 1000); pump(deferred); CHECK(highAttempts == 1);
    ESP.heap = 24000; ESP.block = 1024;
    delay(61000); pump(deferred); CHECK(highAttempts == 1);
    ESP.block = 18000;
    delay(61000); pump(deferred); CHECK(highAttempts == 2 && deferred.getSnapshot().hasTodayHighTemperature);

    reset();
    WeatherClient disconnected; disconnected.begin(); disconnected.requestRefresh(); pump(disconnected);
    highAvailable = true; WiFi.online = false;
    delay(5UL * 60000UL + 1000); pump(disconnected); CHECK(highAttempts == 1);
    WiFi.online = true; pump(disconnected);
    CHECK(disconnected.getSnapshot().hasTodayHighTemperature);

    reset();
    WeatherClient stale; stale.begin(); stale.requestRefresh(); pump(stale);
    const auto oldObservation = stale.getSnapshot().lastUpdated;
    highAvailable = true; currentAvailable = false;
    delay(90UL * 60000UL); pump(stale);
    CHECK(stale.getSnapshot().stale && stale.getSnapshot().hasTodayHighTemperature);
    CHECK(stale.getSnapshot().lastUpdated == oldObservation && stale.successfulRefreshes() == 1);
    CHECK(currentRequests == 2 && forecastRequests == 1 && highAttempts == 2);

    reset();
    WeatherClient midnight; midnight.begin(); midnight.requestRefresh(); pump(midnight);
    highAvailable = true;
    setUtc(utc(2026, 11, 11, 15, 5)); pump(midnight);
    CHECK(midnight.getSnapshot().todayHighDate == "20261112" && highAttempts == 2);
    CHECK(currentRequests == 2 && forecastRequests == 2);

    reset();
    WeatherClient invalidClock; invalidClock.begin(); invalidClock.requestRefresh(); pump(invalidClock);
    highAvailable = true;
    delay(5UL * 60000UL + 1000); setUtc(utc(1970, 1, 1)); pump(invalidClock);
    CHECK(highAttempts == 1);
    setUtc(utc(2026, 11, 11, 0, 11)); delay(61000); pump(invalidClock);
    CHECK(invalidClock.getSnapshot().hasTodayHighTemperature && highAttempts == 2);

    reset(5, UINT32_MAX - 120000ULL);
    WeatherClient wrap; wrap.begin(); wrap.requestRefresh(); pump(wrap);
    highAvailable = true;
    delay(5UL * 60000UL + 1000); pump(wrap);
    CHECK(g_simMs > UINT32_MAX && wrap.getSnapshot().hasTodayHighTemperature);
    CHECK(highAttempts == 2 && currentRequests == 1 && forecastRequests == 1);

    reset();
    WeatherClient queued; queued.begin(); queued.requestRefresh(); pump(queued);
    highAvailable = true;
    delay(5UL * 60000UL + 1000); queued.loop(); // Queue the standalone TMX phase.
    CHECK(queued.getSnapshot().fetching);
    queued.requestRefresh(); // A user request must survive the standalone phase.
    pump(queued);
    CHECK(queued.successfulRefreshes() == 2 && highAttempts == 2 && currentRequests == 2 && forecastRequests == 2);
    WiFiClient::provider = weatherResponse;
}

static void skyContinuityTests() {
    // The SKY byte occupies existing padding before time_t, including on ESP8266.
    struct BeforeSky {
        bool hasTemperature;
        time_t timestamp;
        float temperature, rain, precipitation, precipitationProbability, humidity;
        int weatherCode;
    };
    static_assert(sizeof(BeforeSky) == sizeof(WeatherClient::ForecastEntry), "SKY metadata must not grow entries");
    g_simMs = 0;
    setUtc(utc(2026, 11, 10, 22, 35)); // 07:35 KST
    int observationPty = 0;
    std::string batch = item("T1H", "-2", "20261111", "0700") + ',' + item("SKY", "1", "20261111", "0700") + ',' +
                        item("T1H", "-1", "20261111", "0800") + ',' + item("PTY", "1", "20261111", "0800") + ',' +
                        item("SKY", "4", "20261111", "0800");
    WiFiClient::provider = [&](const std::string& request) {
        if (request.find("getUltraSrtNcst?") != std::string::npos)
            return http(envelope("{\"category\":\"T1H\",\"obsrValue\":\"-2.1\"},"
                                 "{\"category\":\"PTY\",\"obsrValue\":\"" + std::to_string(observationPty) + "\"}"));
        if (request.find("getVilageFcst?") != std::string::npos) return http(envelope(item("TMX", "15")));
        return http(envelope(batch));
    };
    const auto refresh = [](WeatherClient& weather) {
        weather.requestRefresh();
        for (int step = 0; step < 8; ++step) { weather.loop(); delay(250); }
        CHECK(weather.getSnapshot().hasData);
    };
    WeatherClient weather; weather.begin(); refresh(weather);
    CHECK(weather.getSnapshot().currentWeatherCode == 0);
    CHECK(weather.getSnapshot().forecast[1].weatherCode == 61 && weather.getSnapshot().forecast[1].sky == 4);

    setUtc(utc(2026, 11, 10, 22, 50));
    batch = item("T1H", "-1", "20261111", "0800") + ',' + item("PTY", "1", "20261111", "0800") + ',' +
            item("SKY", "4", "20261111", "0800");
    const auto requestsBefore = WiFiClient::requests;
    refresh(weather);
    CHECK(weather.getSnapshot().currentWeatherCode == 0); // Keep 07:00 clear; don't project 08:00 rain.
    CHECK(WiFiClient::requests == requestsBefore + 2); // No extra sky request or repeated daily TMX.

    setUtc(utc(2026, 11, 10, 23, 50));
    batch = item("T1H", "2", "20261111", "0900") + ',' + item("SKY", "1", "20261111", "0900");
    refresh(weather);
    CHECK(weather.getSnapshot().currentWeatherCode == 3); // Retain cached 08:00 sky=4.
    observationPty = 3; refresh(weather);
    CHECK(weather.getSnapshot().currentWeatherCode == 71); // Observed snow overrides sky.
    observationPty = 0;

    // Current-hour SKY remains useful without a current-hour forecast T1H.
    batch = item("SKY", "1", "20261111", "0800") + ',' + item("PTY", "1", "20261111", "0800") + ',' +
            item("T1H", "2", "20261111", "0900") + ',' + item("SKY", "4", "20261111", "0900") + ',' +
            item("T1H", "3", "20261111", "1000") + ',' + item("SKY", "1", "20261111", "1000");
    refresh(weather);
    CHECK(weather.getSnapshot().currentWeatherCode == 0);

    setUtc(utc(2026, 11, 11, 1, 50)); // A two-hour-old cached 10:00 sky must expire.
    batch = item("T1H", "5", "20261111", "1100") + ',' + item("SKY", "4", "20261111", "1100");
    refresh(weather);
    CHECK(weather.getSnapshot().currentWeatherCode == 3);
    setUtc(utc(2026, 11, 11, 1, 49)); // Also reject cache timestamps ahead of a corrected clock.
    batch = item("T1H", "5", "20261111", "1100") + ',' + item("SKY", "1", "20261111", "1100") + ',' +
            item("PTY", "1", "20261111", "1100");
    refresh(weather);
    CHECK(weather.getSnapshot().currentWeatherCode == 0);
    WeatherClient coldStart; coldStart.begin(); refresh(coldStart);
    CHECK(coldStart.getSnapshot().currentWeatherCode == 0); // Next-hour sky, not its rain prediction.

    setUtc(utc(2026, 11, 11, 14, 50)); // 23:50 KST, next forecast hour is on the next date.
    batch = item("T1H", "2", "20261112", "0000") + ',' + item("SKY", "1", "20261112", "0000");
    WeatherClient midnight; midnight.begin(); refresh(midnight);
    CHECK(midnight.getSnapshot().currentWeatherCode == 0);
    setUtc(utc(2026, 11, 11, 15, 50));
    batch = item("T1H", "2", "20261112", "0100") + ',' + item("SKY", "4", "20261112", "0100");
    refresh(midnight);
    CHECK(midnight.getSnapshot().currentWeatherCode == 0); // Cached 00:00 remains date-correct.
    const int originalGrid = configManager.gridX;
    ++configManager.gridX; midnight.configurationChanged(); refresh(midnight);
    CHECK(midnight.getSnapshot().currentWeatherCode == 3); // Do not carry the preceding region's sky.
    configManager.gridX = originalGrid;

    for (const char* value : {"1junk", "0", "5", "NaN"}) {
        std::array<WeatherClient::ForecastEntry, KMA_FORECAST_BUFFER_COUNT> invalid{};
        size_t count = 0;
        CHECK(applyKmaForecastObject(item("SKY", value).c_str(), invalid, count));
        CHECK(invalid[0].sky == -1 && invalid[0].weatherCode == -1);
    }
    WiFiClient::provider = weatherResponse;
}

static void lifecycleTests() {
    highRequests = 0;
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

static ClockDashboard::Scene sceneFromSnapshot(const WeatherClient::Snapshot& snapshot) {
    ClockDashboard::Input input;
    input.showClock = input.showWeather = input.validTime = true;
    input.now = test_time(nullptr);
    input.weather.hasData = snapshot.hasData;
    input.weather.stale = snapshot.stale;
    input.weather.currentWeatherCode = snapshot.currentWeatherCode;
    input.weather.hasTodayHighTemperature = snapshot.hasTodayHighTemperature;
    input.weather.todayHighTemperature = snapshot.todayHighTemperature;
    input.weather.todayHighDate = snapshot.todayHighDate.c_str();
    for (size_t i = 0; i < snapshot.forecast.size(); ++i) {
        input.weather.forecast[i].hasData = snapshot.forecast[i].timestamp > 0;
        input.weather.forecast[i].timestamp = snapshot.forecast[i].timestamp;
        input.weather.forecast[i].temperature = snapshot.forecast[i].temperature;
        input.weather.forecast[i].weatherCode = snapshot.forecast[i].weatherCode;
    }
    return ClockDashboard::buildScene(input);
}

static void freshnessTests() {
#ifdef _WIN32
    _putenv_s("TZ", "KST-9"); _tzset();
#else
    setenv("TZ", "KST-9", 1); tzset();
#endif
    g_simMs = 0;
    setUtc(utc(2026, 11, 11, 6));
    WiFi.online = true;
    WiFiClient::provider = weatherResponse;
    const auto refresh = [](WeatherClient& weather) {
        weather.requestRefresh();
        for (int step = 0; step < 8; ++step) { weather.loop(); delay(250); }
        CHECK(weather.getSnapshot().hasData && !weather.getSnapshot().stale);
    };
    WeatherClient weather; weather.begin(); refresh(weather);
    CHECK(sceneFromSnapshot(weather.getSnapshot()).weatherIconCode >= 0);
    WiFi.online = false;
    const auto requestsBefore = WiFiClient::requests;
    for (int minute = 0; minute < 180; ++minute) { delay(60000); weather.loop(); }
    CHECK(weather.getSnapshot().hasData && weather.getSnapshot().stale);
    const auto offline = sceneFromSnapshot(weather.getSnapshot());
    CHECK(offline.weatherIconCode == -1 && offline.todayHighLabel == "↑8");
    CHECK(offline.weatherForecastVisuals[0].hasData); // Still-valid cached forecasts remain available.
    CHECK(WiFiClient::requests == requestsBefore);
    WiFi.online = true; refresh(weather);
    CHECK(sceneFromSnapshot(weather.getSnapshot()).weatherIconCode >= 0);

    WiFi.online = false;
    delay(89UL * 60000UL); weather.loop();
    CHECK(!weather.getSnapshot().stale);
    setUtc(utc(2026, 11, 11, 8)); // Move wall clock backwards without resetting data age.
    weather.loop(); CHECK(!weather.getSnapshot().stale);
    delay(61000); weather.loop(); CHECK(weather.getSnapshot().stale);
    g_simMs += static_cast<uint64_t>(UINT32_MAX) + 1;
    weather.loop(); CHECK(weather.getSnapshot().stale); // Expiry cannot turn fresh again after wrap.

    g_simMs = UINT32_MAX - 60000ULL;
    setUtc(utc(2026, 11, 11, 6));
    WiFi.online = true;
    WeatherClient wrap; wrap.begin(); refresh(wrap);
    WiFi.online = false;
    delay(WEATHER_STALE_AFTER_MS); wrap.loop();
    CHECK(wrap.getSnapshot().stale);
    WiFi.online = true; refresh(wrap);
    WiFiClient::provider = [](const std::string&) { return "HTTP/1.0 503 Unavailable\r\nContent-Length: 0\r\n\r\n"; };
    delay(WEATHER_STALE_AFTER_MS); wrap.loop();
    for (int step = 0; step < 8; ++step) { wrap.loop(); delay(250); }
    CHECK(wrap.getSnapshot().stale && wrap.failedRefreshes() > 0); // Service outage with Wi-Fi still connected.
    WiFiClient::provider = weatherResponse;
    refresh(wrap);
}

static void automaticRecoveryTests() {
    g_simMs = 1000;
    setUtc(utc(2026, 11, 11, 6));
    WiFi.online = true; WiFi.dnsOk = true;
    ESP.heap = 24000; ESP.block = 18000;
    bool failing = true;
    WiFiClient::provider = [&](const std::string& request) {
        CHECK(request.find("User-Agent:") == std::string::npos);
        return failing ? std::string("HTTP/1.0 503 Unavailable\r\nContent-Length: 0\r\n\r\n") : weatherResponse(request);
    };
    WeatherClient weather; weather.begin();
    const auto dnsBefore = WiFi.dnsRequests;
    for (unsigned minute = 0; minute < 25; ++minute) {
        for (unsigned phase = 0; phase < 8; ++phase) weather.loop();
        delay(60000);
    }
    CHECK(weather.failedRefreshes() >= 5);
    CHECK(WiFi.dnsRequests >= dnsBefore + 5);
    const auto failures = weather.failedRefreshes();
    failing = false; // No reboot, configuration reset, or manual refresh.
    for (unsigned minute = 0; minute < 6; ++minute) {
        for (unsigned phase = 0; phase < 8; ++phase) weather.loop();
        delay(60000);
    }
    CHECK(weather.successfulRefreshes() > 0);
    CHECK(weather.failedRefreshes() == failures);
    CHECK(weather.getSnapshot().hasData && !weather.getSnapshot().stale);
    CHECK(sceneFromSnapshot(weather.getSnapshot()).weatherForecastVisuals[0].hasData);
    WiFiClient::provider = weatherResponse;
}

static void tests() { parserTests(); numericFieldTests(); dailyHighRetryTests(); httpTests(); skyContinuityTests(); freshnessTests(); automaticRecoveryTests(); lifecycleTests(); }
int main() { return runTests(tests, "weather/HTTP/lifecycle"); }
