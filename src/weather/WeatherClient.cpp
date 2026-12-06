// SPDX-License-Identifier: GPL-3.0-or-later
/*
 * SmallTV-Ultra Korean Custom Firmware
 * Copyright (C) 2026 Times-Z
 */

#include "weather/WeatherClient.h"

#include <Client.h>
#include <Logger.h>
#include <WiFiClient.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <cctype>

#include "config/ConfigManager.h"
#include "display/DisplayManager.h"
#include "wireless/WiFiManager.h"
#include "weather/BoundedHttpReader.h"
#include "weather/KmaJson.h"
#include "runtime/Timing.h"

extern ConfigManager configManager;

static constexpr const char* TAG = "WeatherClient";
static constexpr double LOCAL_PI = 3.14159265358979323846;
static constexpr unsigned long WEATHER_REFRESH_INTERVAL_MS = 15UL * 60UL * 1000UL;
static constexpr unsigned long WEATHER_INITIAL_RETRY_MS = 30UL * 1000UL;
static constexpr unsigned long WEATHER_STALE_RETRY_MS = 60UL * 1000UL;
static constexpr unsigned long WEATHER_TIME_SYNC_RETRY_MS = 5UL * 1000UL;
static constexpr unsigned long KMA_STABLE_REFRESH_MINUTE = 50UL;
static constexpr size_t WEATHER_DISPLAY_FORECAST_COUNT = 4;
static constexpr size_t WEATHER_SNAPSHOT_FORECAST_COUNT = WEATHER_DISPLAY_FORECAST_COUNT + 1;
static constexpr size_t KMA_FORECAST_BUFFER_COUNT = 8;
static constexpr const char* KMA_API_HOST = "apihub.kma.go.kr";
static constexpr uint16_t KMA_API_PORT = 80;
static constexpr unsigned long DISPLAY_PUMP_INTERVAL_MS = 100UL;
static constexpr unsigned long KMA_DNS_CACHE_TTL_MS = 6UL * 60UL * 60UL * 1000UL;
static constexpr uint32_t KMA_DNS_TIMEOUT_MS = 3000;
static constexpr time_t KMA_SKY_CACHE_MAX_AGE_SECONDS = 90L * 60L;
static constexpr uint32_t WEATHER_STALE_AFTER_MS = 90UL * 60UL * 1000UL;
static constexpr uint32_t WEATHER_DAILY_HIGH_RETRY_MS = 5UL * 60UL * 1000UL;
static constexpr uint32_t KMA_CONNECT_TIMEOUT_MS = 1500;

static void serviceWatchdog() {
    static uint32_t lastServiceMs = 0;
    static uint32_t lastDisplayMs = 0;
    const uint32_t now = millis();
    if (Timing::elapsed(now, lastServiceMs) < 32) return;
    lastServiceMs = now;
    if (Timing::elapsed(now, lastDisplayMs) >= DISPLAY_PUMP_INTERVAL_MS) {
        lastDisplayMs = now;
        DisplayManager::update();
    }
    // Do not dispatch HTTP handlers inside an active weather transaction: OTA
    // can unmount LittleFS, and handlers can invalidate in-flight configuration.
    delay(1);
}

static bool parseNumberPrefix(const char* value, float& number, const char*& suffix) {
    if (value == nullptr || value[0] == '\0') return false;
    char* end = nullptr;
    number = strtof(value, &end);
    if (end == value || !std::isfinite(number)) return false;
    while (isspace(static_cast<unsigned char>(*end))) ++end;
    suffix = end;
    return true;
}

static float parseHumidity(const char* value) {
    float humidity;
    const char* suffix;
    return parseNumberPrefix(value, humidity, suffix) && *suffix == '\0' && humidity >= 0.0F && humidity <= 100.0F
               ? humidity : -1.0F;
}

static float parseRainAmount(const char* value) {
    float rain;
    const char* suffix;
    if (!parseNumberPrefix(value, rain, suffix) || rain < 0.0F || rain > 1000.0F) return 0.0F;
    if (*suffix == '\0') return rain;
    // KMA forecast RN1 also uses "1.0mm 미만", "30.0~50.0mm"
    // and "50.0mm 이상". Retain their numeric lower bound.
    if (*suffix == '~') {
        float upper;
        if (!parseNumberPrefix(suffix + 1, upper, suffix) || upper < rain || upper > 1000.0F) return 0.0F;
    }
    if (strncmp(suffix, "mm", 2) != 0) return 0.0F;
    suffix += 2;
    while (isspace(static_cast<unsigned char>(*suffix))) ++suffix;
    if (strncmp(suffix, "미만", sizeof("미만") - 1) == 0) suffix += sizeof("미만") - 1;
    else if (strncmp(suffix, "이상", sizeof("이상") - 1) == 0) suffix += sizeof("이상") - 1;
    while (isspace(static_cast<unsigned char>(*suffix))) ++suffix;
    return *suffix == '\0' ? rain : 0.0F;
}

static int parsePrecipitationType(const char* value) {
    if (value == nullptr || *value == '\0') return 0;
    char* end = nullptr;
    const long type = strtol(value, &end, 10);
    while (isspace(static_cast<unsigned char>(*end))) ++end;
    return end != value && *end == '\0' && type >= 0 && type <= 7 ? static_cast<int>(type) : 0;
}

static bool parseTemperature(const char* value, float& temperature) {
    char* end = nullptr;
    const float parsed = strtof(value, &end);
    while (end != nullptr && isspace(static_cast<unsigned char>(*end))) ++end;
    if (end == value || *end != '\0' || !std::isfinite(parsed) || parsed < -80.0F || parsed > 60.0F) return false;
    temperature = parsed;
    return true;
}

static auto copyJsonField(const char* json, const char* key, char* out, size_t outSize) -> bool {
    if (out == nullptr || outSize == 0) {
        return false;
    }
    out[0] = '\0';

    char pattern[40] = {};
    snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    const char* cursor = strstr(json, pattern);
    if (cursor == nullptr) {
        return false;
    }

    cursor += strlen(pattern);
    while (isspace(static_cast<unsigned char>(*cursor))) ++cursor;
    if (*cursor++ != ':') return false;
    while (isspace(static_cast<unsigned char>(*cursor))) ++cursor;

    bool quoted = false;
    if (*cursor == '"') {
        quoted = true;
        ++cursor;
    }

    size_t written = 0;
    while (*cursor != '\0' && written + 1 < outSize) {
        if (quoted) {
            if (*cursor == '"') {
                break;
            }
            if (*cursor == '\\' && cursor[1] != '\0') {
                ++cursor;
            }
        } else if (*cursor == ',' || *cursor == '}') {
            break;
        }

        out[written++] = *cursor++;
    }

    out[written] = '\0';
    return written > 0 && (quoted ? *cursor == '"' : (*cursor == ',' || *cursor == '}'));
}

static auto daysFromCivil(int year, unsigned month, unsigned day) -> long {
    year -= month <= 2 ? 1 : 0;
    const int era = (year >= 0 ? year : year - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(year - era * 400);
    const unsigned doy = (153 * (month + (month > 2 ? -3 : 9)) + 2) / 5 + day - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097L + static_cast<long>(doe) - 719468L;
}

static auto makeDisplayTimestamp(const String& ymd, const String& hour) -> time_t {
    if (ymd.length() < 8 || hour.length() < 2) {
        return 0;
    }

    const int year = ymd.substring(0, 4).toInt();
    const unsigned month = static_cast<unsigned>(ymd.substring(4, 6).toInt());
    const unsigned day = static_cast<unsigned>(ymd.substring(6, 8).toInt());
    const long days = daysFromCivil(year, month, day);
    return static_cast<time_t>((days * 24L * 60L * 60L) + (hour.substring(0, 2).toInt() * 60L * 60L));
}

static auto makeDisplayTimestamp(const char* ymd, const char* hour) -> time_t {
    if (ymd == nullptr || hour == nullptr || strlen(ymd) < 8 || strlen(hour) < 2) {
        return 0;
    }

    char part[5] = {};
    memcpy(part, ymd, 4);
    const int year = atoi(part);
    part[0] = ymd[4];
    part[1] = ymd[5];
    part[2] = '\0';
    const unsigned month = static_cast<unsigned>(atoi(part));
    part[0] = ymd[6];
    part[1] = ymd[7];
    const unsigned day = static_cast<unsigned>(atoi(part));
    part[0] = hour[0];
    part[1] = hour[1];
    const long days = daysFromCivil(year, month, day);
    return static_cast<time_t>((days * 24L * 60L * 60L) + (atoi(part) * 60L * 60L));
}

static auto kstNowTm() -> tm {
    const time_t now = time(nullptr) + (9L * 60L * 60L);
    tm out{};
    tm* timeInfo = gmtime(&now);
    if (timeInfo != nullptr) {
        out = *timeInfo;
    }
    return out;
}

static auto nextKmaStableRefreshDelayMs() -> unsigned long {
    const time_t nowUtc = time(nullptr);
    if (nowUtc < 1700000000L) {
        return WEATHER_REFRESH_INTERVAL_MS;
    }

    const time_t nowKst = nowUtc + (9L * 60L * 60L);
    tm* timeInfo = gmtime(&nowKst);
    if (timeInfo == nullptr) {
        return WEATHER_REFRESH_INTERVAL_MS;
    }

    const unsigned long secondInHour =
        (static_cast<unsigned long>(timeInfo->tm_min) * 60UL) + static_cast<unsigned long>(timeInfo->tm_sec);
    const unsigned long targetSecond = KMA_STABLE_REFRESH_MINUTE * 60UL;
    const unsigned long delaySeconds =
        secondInHour < targetSecond ? (targetSecond - secondInHour) : ((60UL * 60UL) - secondInHour + targetSecond);

    return delaySeconds * 1000UL;
}

static auto formatKstDate(const tm& timeInfo) -> String {
    String value = String(timeInfo.tm_year + 1900);
    if (timeInfo.tm_mon + 1 < 10) {
        value += '0';
    }
    value += String(timeInfo.tm_mon + 1);
    if (timeInfo.tm_mday < 10) {
        value += '0';
    }
    value += String(timeInfo.tm_mday);
    return value;
}

static auto formatHourMinute(const tm& timeInfo, int minute) -> String {
    char buffer[8] = {};
    const int hour = std::max(0, std::min(23, timeInfo.tm_hour));
    const int safeMinute = std::max(0, std::min(59, minute));
    snprintf(buffer, sizeof(buffer), "%02d%02d", hour, safeMinute);
    return buffer;
}

static auto latestKmaVilageBaseTm(const tm& nowKst) -> tm {
    // The latest evening run no longer contains today's TMX. Use a fixed
    // whole-day forecast, then cache it for the date and grid.
    int selectedHour = (nowKst.tm_hour > 2 || (nowKst.tm_hour == 2 && nowKst.tm_min >= 10)) ? 2 : -1;

    tm base = nowKst;
    if (selectedHour < 0) {
        const time_t previousDay = makeDisplayTimestamp(formatKstDate(nowKst), String("00")) - (60L * 60L);
        tm* previousInfo = gmtime(&previousDay);
        if (previousInfo != nullptr) {
            base = *previousInfo;
        }
        selectedHour = 23;
    }

    base.tm_hour = selectedHour;
    base.tm_min = 0;
    base.tm_sec = 0;
    return base;
}

static auto makeKstHourTimestamp(const tm& timeInfo) -> time_t {
    char hour[4] = {};
    snprintf(hour, sizeof(hour), "%02d", timeInfo.tm_hour);
    return makeDisplayTimestamp(formatKstDate(timeInfo), String(hour));
}

static auto mapKmaWeatherCode(int sky, int pty) -> int {
    switch (pty) {
        case 1:
        case 5:
            return 61;
        case 2:
        case 3:
        case 6:
        case 7:
            return 71;
        default:
            break;
    }

    if (sky <= 1) {
        return 0;
    }
    return 3;
}

static int currentSkyForHour(const std::array<WeatherClient::ForecastEntry, KMA_FORECAST_BUFFER_COUNT>& forecast,
                            const WeatherClient::Snapshot& previous, time_t currentHour, time_t nowUtc) {
    const auto atHour = [currentHour](const auto& entries) {
        for (const auto& entry : entries)
            if (entry.timestamp == currentHour && entry.sky >= 1 && entry.sky <= 4) return static_cast<int>(entry.sky);
        return -1;
    };
    const int fresh = atHour(forecast);
    if (fresh >= 0) return fresh;
    // The batch published at HH:30 starts at HH+1. Preserve the current hour
    // from the preceding batch instead of replacing clear skies with default cloud.
    if (previous.lastUpdated > 0 && nowUtc >= previous.lastUpdated &&
        nowUtc - previous.lastUpdated <= KMA_SKY_CACHE_MAX_AGE_SECONDS) {
        const int cached = atHour(previous.forecast);
        if (cached >= 0) return cached;
    }
    // Cold start after publication: use only the nearest next-hour sky, never
    // its predicted rain/snow. Current precipitation comes from observations.
    const WeatherClient::ForecastEntry* nearest = nullptr;
    for (const auto& entry : forecast) {
        if (entry.sky < 1 || entry.sky > 4 || entry.timestamp <= currentHour || entry.timestamp - currentHour > 3600) continue;
        if (nearest == nullptr || entry.timestamp < nearest->timestamp) nearest = &entry;
    }
    return nearest != nullptr ? nearest->sky : -1;
}

static bool applyKmaForecastObject(const char* objectJson,
                                   std::array<WeatherClient::ForecastEntry, KMA_FORECAST_BUFFER_COUNT>& forecast,
                                   size_t& forecastCount) {
    char category[8] = {};
    char fcstDate[12] = {};
    char fcstTime[8] = {};
    char fcstValue[24] = {};
    if (!copyJsonField(objectJson, "category", category, sizeof(category)) ||
        !copyJsonField(objectJson, "fcstDate", fcstDate, sizeof(fcstDate)) ||
        !copyJsonField(objectJson, "fcstTime", fcstTime, sizeof(fcstTime)) ||
        !copyJsonField(objectJson, "fcstValue", fcstValue, sizeof(fcstValue))) {
        return false;
    }

    if (strcmp(category, "T1H") != 0 && strcmp(category, "RN1") != 0 && strcmp(category, "PTY") != 0 &&
        strcmp(category, "SKY") != 0 && strcmp(category, "REH") != 0) {
        return false;
    }

    const time_t timestamp = makeDisplayTimestamp(fcstDate, fcstTime);
    size_t index = 0;
    while (index < forecastCount && forecast[index].timestamp != timestamp) {
        ++index;
    }
    if (index >= forecast.size()) {
        return false;
    }
    if (index == forecastCount) {
        forecast[index].timestamp = timestamp;
        ++forecastCount;
    }

    WeatherClient::ForecastEntry& entry = forecast[index];
    if (strcmp(category, "T1H") == 0) {
        entry.hasTemperature = parseTemperature(fcstValue, entry.temperature);
    } else if (strcmp(category, "RN1") == 0) {
        entry.rain = parseRainAmount(fcstValue);
        entry.precipitation = entry.rain;
    } else if (strcmp(category, "REH") == 0) {
        entry.humidity = parseHumidity(fcstValue);
    } else if (strcmp(category, "PTY") == 0) {
        const int pty = parsePrecipitationType(fcstValue);
        if (pty != 0) {
            entry.weatherCode = mapKmaWeatherCode(3, pty);
        }
    } else if (strcmp(category, "SKY") == 0) {
        char* end = nullptr;
        const long sky = strtol(fcstValue, &end, 10);
        while (isspace(static_cast<unsigned char>(*end))) ++end;
        if (end != fcstValue && *end == '\0' && sky >= 1 && sky <= 4) {
            entry.sky = static_cast<int8_t>(sky);
            if (entry.weatherCode < 0) entry.weatherCode = mapKmaWeatherCode(entry.sky, 0);
        }
    }

    return true;
}

static bool finishKmaParse(const BoundedHttpReader& response, const KmaObjectStream& objects,
                          bool responseOk, bool hasData, const char** failureReason) {
    const char* reason = !response.complete() ? response.errorName() :
                         !objects.complete() ? "invalid-json" :
                         !responseOk ? "api-result" : !hasData ? "missing-data" : nullptr;
    if (failureReason != nullptr) *failureReason = reason;
    return reason == nullptr;
}

static void logKmaResponseFailure(const char* kind, const BoundedHttpReader& response, const char* reason) {
    char warning[64];
    snprintf(warning, sizeof(warning), "KMA %s HTTP %u, %uB %lums %s", kind, response.statusCode(),
             static_cast<unsigned>(response.bodyBytes()), static_cast<unsigned long>(response.elapsedMs()),
             reason != nullptr ? reason : response.errorName());
    Logger::warn(warning, TAG);
}

static bool parseKmaForecastStream(BoundedHttpReader& response,
                                   std::array<WeatherClient::ForecastEntry, KMA_FORECAST_BUFFER_COUNT>& forecast,
                                   const char** failureReason = nullptr) {
    forecast = {};
    size_t forecastCount = 0;
    KmaObjectStream objects;
    bool responseOk = false;
    int value;
    while ((value = response.read()) >= 0) {
        if (!objects.push(static_cast<char>(value))) continue;
        char code[8] = {};
        if (copyJsonField(objects.object(), "resultCode", code, sizeof(code))) responseOk = strcmp(code, "00") == 0;
        applyKmaForecastObject(objects.object(), forecast, forecastCount);
    }
    bool hasTemperature = false;
    for (const auto& entry : forecast) hasTemperature |= entry.hasTemperature;
    return finishKmaParse(response, objects, responseOk, hasTemperature, failureReason);
}

static bool parseKmaCurrentStream(BoundedHttpReader& response,
                                  float& currentTemperature,
                                  float& currentRain,
                                  float& currentHumidity,
                                  int& currentPty,
                                  const char** failureReason = nullptr) {
    currentTemperature = 0.0F;
    currentRain = 0.0F;
    currentHumidity = -1.0F;
    currentPty = 0;
    KmaObjectStream objects;
    bool responseOk = false;
    bool sawTemperature = false;
    int c;
    while ((c = response.read()) >= 0) {
        if (!objects.push(static_cast<char>(c))) continue;
        const char* objectJson = objects.object();
        char code[8] = {};
        if (copyJsonField(objectJson, "resultCode", code, sizeof(code))) responseOk = strcmp(code, "00") == 0;
        char category[8] = {};
        char value[24] = {};
        if (!copyJsonField(objectJson, "category", category, sizeof(category)) ||
            !copyJsonField(objectJson, "obsrValue", value, sizeof(value))) continue;
        if (strcmp(category, "T1H") == 0) {
            sawTemperature = parseTemperature(value, currentTemperature);
        } else if (strcmp(category, "RN1") == 0) {
            currentRain = parseRainAmount(value);
        } else if (strcmp(category, "REH") == 0) {
            currentHumidity = parseHumidity(value);
        } else if (strcmp(category, "PTY") == 0) {
            currentPty = parsePrecipitationType(value);
        }
    }
    return finishKmaParse(response, objects, responseOk, sawTemperature, failureReason);
}

static bool parseKmaDailyHighStream(BoundedHttpReader& response,
                                    const String& todayDate,
                                    float& todayHighTemperature,
                                    String& highDate,
                                    const char** failureReason = nullptr) {
    KmaObjectStream objects;
    bool responseOk = false;
    bool foundTmx = false;
    float temperature = 0.0F;
    int c;
    while ((c = response.read()) >= 0) {
        if (!objects.push(static_cast<char>(c))) continue;
        const char* objectJson = objects.object();
        char code[8] = {};
        if (copyJsonField(objectJson, "resultCode", code, sizeof(code))) responseOk = strcmp(code, "00") == 0;
        char category[8] = {};
        char fcstDate[12] = {};
        char value[24] = {};
        if (copyJsonField(objectJson, "category", category, sizeof(category)) && strcmp(category, "TMX") == 0 &&
            copyJsonField(objectJson, "fcstDate", fcstDate, sizeof(fcstDate)) && todayDate == fcstDate &&
            copyJsonField(objectJson, "fcstValue", value, sizeof(value)) && parseTemperature(value, temperature)) {
            foundTmx = true;
        }
    }
    if (!finishKmaParse(response, objects, responseOk, foundTmx, failureReason)) return false;
    todayHighTemperature = temperature;
    highDate = todayDate;
    return true;
}

static bool fetchKmaDailyHighTemperature(const IPAddress& address,
                                         const String& apiKey,
                                         const String& todayDate,
                                         const String& baseDate,
                                         const String& baseTime,
                                         int nx,
                                         int ny,
                                         float& todayHighTemperature,
                                         String& highDate) {
    const String basePath = "/api/typ02/openApi/VilageFcstInfoService_2.0";
    const String path = basePath + "/getVilageFcst?pageNo=1&numOfRows=300&dataType=JSON&base_date=" +
                        baseDate + "&base_time=" + baseTime + "&nx=" + String(nx) + "&ny=" + String(ny) +
                        "&authKey=" + apiKey;

    WiFiClient client;
    client.setTimeout(KMA_CONNECT_TIMEOUT_MS);
    if (!client.connect(address, KMA_API_PORT)) {
        Logger::warn("KMA TMX connect failed", TAG);
        return false;
    }

    serviceWatchdog();
    client.setTimeout(2500);
    client.print(F("GET "));
    client.print(path);
    client.print(F(" HTTP/1.0\r\nHost: "));
    client.print(KMA_API_HOST);
    client.print(F("\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n"));

    BoundedHttpReader response(client, serviceWatchdog);
    const char* failureReason = nullptr;
    const bool parsed = response.begin() &&
        parseKmaDailyHighStream(response, todayDate, todayHighTemperature, highDate, &failureReason);
    if (!parsed) {
        logKmaResponseFailure("TMX", response, failureReason);
    }
    client.stop();
    serviceWatchdog();
    return parsed;
}

static void latLonToKmaGrid(float latitude, float longitude, int& nx, int& ny) {
    static constexpr double RE = 6371.00877;
    static constexpr double GRID = 5.0;
    static constexpr double SLAT1 = 30.0;
    static constexpr double SLAT2 = 60.0;
    static constexpr double OLON = 126.0;
    static constexpr double OLAT = 38.0;
    static constexpr double XO = 43.0;
    static constexpr double YO = 136.0;
    static constexpr double DEGRAD = LOCAL_PI / 180.0;

    const double re = RE / GRID;
    const double slat1 = SLAT1 * DEGRAD;
    const double slat2 = SLAT2 * DEGRAD;
    const double olon = OLON * DEGRAD;
    const double olat = OLAT * DEGRAD;
    double sn = tan(LOCAL_PI * 0.25 + slat2 * 0.5) / tan(LOCAL_PI * 0.25 + slat1 * 0.5);
    sn = log(cos(slat1) / cos(slat2)) / log(sn);
    double sf = tan(LOCAL_PI * 0.25 + slat1 * 0.5);
    sf = pow(sf, sn) * cos(slat1) / sn;
    double ro = tan(LOCAL_PI * 0.25 + olat * 0.5);
    ro = re * sf / pow(ro, sn);
    double ra = tan(LOCAL_PI * 0.25 + latitude * DEGRAD * 0.5);
    ra = re * sf / pow(ra, sn);
    double theta = longitude * DEGRAD - olon;
    if (theta > LOCAL_PI) {
        theta -= 2.0 * LOCAL_PI;
    }
    if (theta < -LOCAL_PI) {
        theta += 2.0 * LOCAL_PI;
    }
    theta *= sn;
    nx = static_cast<int>(floor(ra * sin(theta) + XO + 0.5));
    ny = static_cast<int>(floor(ro - ra * cos(theta) + YO + 0.5));
}

WeatherClient::WeatherClient() = default;

void WeatherClient::begin() {
    _snapshot = Snapshot{};
    _lastSuccessfulRefreshMs = 0;
    _dailyHighRetryPending = false;
    _dailyHighFailures = 0;
    _snapshot.status = "weather idle";
    _nextRefreshMs = millis() + WEATHER_INITIAL_RETRY_MS;
}

void WeatherClient::loop() {
    const tm nowKst = kstNowTm();
    if (nowKst.tm_year + 1900 >= 2024) {
        const String today = formatKstDate(nowKst);
        if (_calendarDate != today) {
            _calendarDate = today;
            _snapshot.hasTodayHighTemperature = false;
            _snapshot.todayHighTemperature = 0.0F;
            _snapshot.todayHighDate = "";
            _highBaseKey = "";
            _dailyHighRetryPending = false;
            _dailyHighFailures = 0;
            _refreshPhase = RefreshPhase::Idle;
            _snapshot.fetching = false;
            _nextRefreshMs = millis();
            DisplayManager::invalidateWeather();
        }
    }
    // Use elapsed device time so an NTP correction cannot keep old observations
    // fresh. Latch expiry until new data arrives, including across millis wrap.
    if (_snapshot.hasData && !_snapshot.stale &&
        Timing::elapsed(millis(), _lastSuccessfulRefreshMs) >= WEATHER_STALE_AFTER_MS) {
        _snapshot.stale = true;
        DisplayManager::invalidateWeather();
    }
    if (!configManager.isWeatherEnabled()) {
        _snapshot.fetching = false;
        _refreshPhase = RefreshPhase::Idle;
        return;
    }

    if (!WiFiManager::isConnected()) {
        _snapshot.fetching = false;
        _refreshPhase = RefreshPhase::Idle;
        _nextRefreshMs = millis() + WEATHER_INITIAL_RETRY_MS;
        _snapshot.status = "network unavailable";
        return;
    }

    if (_refreshPhase != RefreshPhase::Idle) {
        runKmaRefreshStep();
        return;
    }

    const unsigned long nowMs = millis();
    if (Timing::due(nowMs, _nextRefreshMs)) {
        fetchForecast();
    } else if (_dailyHighRetryPending && Timing::due(nowMs, _nextDailyHighRetryMs)) {
        if (nowKst.tm_year + 1900 < 2024 || ESP.getFreeHeap() < 6000 || ESP.getMaxFreeBlockSize() < 2048) {
            _nextDailyHighRetryMs = nowMs + 60000UL;
            return;
        }
        if (!resolveKmaAddressStep()) {
            scheduleDailyHighRetry();
            return;
        }
        _snapshot.fetching = true;
        _snapshot.status = "kma daily high retry queued";
        _refreshPhase = RefreshPhase::DailyHighRetry;
    }
}

bool WeatherClient::refreshNow() {
    requestRefresh();
    return true;
}

void WeatherClient::requestRefresh(unsigned long delayMs) {
    _snapshot.status = "refresh queued";
    _refreshRequested = _refreshPhase != RefreshPhase::Idle;
    _nextRefreshMs = millis() + delayMs;
}

void WeatherClient::configurationChanged() {
    _refreshPhase = RefreshPhase::Idle;
    _snapshot = Snapshot{};
    _lastSuccessfulRefreshMs = 0;
    _dailyHighRetryPending = false;
    _dailyHighFailures = 0;
    _highBaseKey = "";
    _failures = 0;
    _refreshRequested = false;
    _kmaAddressResolvedMs = 0;
    requestRefresh();
    DisplayManager::invalidateWeather();
}

auto WeatherClient::getSnapshot() const -> const Snapshot& { return _snapshot; }

bool WeatherClient::startKmaRefresh() {
    if (_refreshPhase != RefreshPhase::Idle) {
        return true;
    }

    if (ESP.getFreeHeap() < 6000 || ESP.getMaxFreeBlockSize() < 2048) {
        _snapshot.status = "weather deferred: low heap";
        _nextRefreshMs = millis() + 60000UL;
        return false;
    }

    _snapshot.status = "kma current queued";
    _snapshot.fetching = true;
    serviceWatchdog();

    const String apiKey = configManager.getWeatherKmaApiKey();
    if (apiKey.length() == 0) {
        _snapshot.status = "kma api key missing";
        _snapshot.fetching = false;
        return false;
    }

    const float latitude = configManager.getWeatherLatitude();
    const float longitude = configManager.getWeatherLongitude();
    if (latitude < -90.0F || latitude > 90.0F || longitude < -180.0F || longitude > 180.0F ||
        (latitude == 0.0F && longitude == 0.0F)) {
        _snapshot.status = "invalid weather coordinates";
        _snapshot.fetching = false;
        return false;
    }

    _pendingNx = configManager.getWeatherKmaGridX();
    _pendingNy = configManager.getWeatherKmaGridY();
    if (_pendingNx <= 0 || _pendingNy <= 0) {
        latLonToKmaGrid(latitude, longitude, _pendingNx, _pendingNy);
    }

    tm nowKst = kstNowTm();
    if (nowKst.tm_year + 1900 < 2024) {
        _snapshot.status = "time not synced";
        _snapshot.fetching = false;
        _nextRefreshMs = millis() + WEATHER_TIME_SYNC_RETRY_MS;
        return false;
    }

    tm ncstBase = nowKst;
    if (ncstBase.tm_min < 40) {
        time_t adjusted = time(nullptr) + (8L * 60L * 60L);
        tm* adjustedInfo = gmtime(&adjusted);
        if (adjustedInfo != nullptr) {
            ncstBase = *adjustedInfo;
        }
    }
    tm ultraBase = nowKst;
    if (ultraBase.tm_min < 45) {
        time_t adjusted = time(nullptr) + (8L * 60L * 60L);
        tm* adjustedInfo = gmtime(&adjusted);
        if (adjustedInfo != nullptr) {
            ultraBase = *adjustedInfo;
        }
    }

    _pendingNcstDate = formatKstDate(ncstBase);
    _pendingNcstTime = formatHourMinute(ncstBase, 0);
    _pendingUltraDate = formatKstDate(ultraBase);
    _pendingUltraTime = formatHourMinute(ultraBase, 30);
    _pendingCurrentTemperature = 0.0F;
    _pendingCurrentRain = 0.0F;
    _pendingCurrentHumidity = -1.0F;
    _pendingCurrentPty = 0;
    _forecastAttempt = 0;
    _refreshPhase = RefreshPhase::Resolve;
    return true;
}

bool WeatherClient::runKmaRefreshStep() {
    switch (_refreshPhase) {
        case RefreshPhase::Resolve:
            if (!resolveKmaAddressStep()) {
                finishKmaRefresh(false);
                return false;
            }
            _refreshPhase = RefreshPhase::Current;
            _snapshot.status = "kma current queued";
            return true;
        case RefreshPhase::Current:
            if (!fetchKmaCurrentStep()) {
                finishKmaRefresh(false);
                return false;
            }
            _refreshPhase = RefreshPhase::Forecast;
            _snapshot.status = "kma forecast queued";
            return true;
        case RefreshPhase::Forecast:
            switch (fetchKmaForecastStep()) {
                case StepResult::Success:
                    DisplayManager::invalidateWeather();
                    _refreshPhase = RefreshPhase::DailyHigh;
                    return true;
                case StepResult::Continue:
                    return true;
                case StepResult::Failed:
                default:
                    finishKmaRefresh(false);
                    return false;
            }
        case RefreshPhase::DailyHigh:
            fetchKmaDailyHighStep();
            finishKmaRefresh(true);
            return true;
        case RefreshPhase::DailyHighRetry:
            fetchKmaDailyHighStep();
            _snapshot.fetching = false;
            _refreshPhase = RefreshPhase::Idle;
            if (_refreshRequested) {
                _refreshRequested = false;
                _nextRefreshMs = millis();
            }
            DisplayManager::invalidateWeather();
            return true;
        case RefreshPhase::Idle:
        default:
            return true;
    }
}

bool WeatherClient::resolveKmaAddressStep() {
    const unsigned long nowMs = millis();
    if (_kmaAddressResolvedMs != 0 && Timing::elapsed(nowMs, _kmaAddressResolvedMs) < KMA_DNS_CACHE_TTL_MS) {
        return true;
    }

    _snapshot.status = "kma dns refresh";
    serviceWatchdog();

    IPAddress resolved;
    if (WiFi.hostByName(KMA_API_HOST, resolved, KMA_DNS_TIMEOUT_MS) != 1) {
        _snapshot.status = "kma dns failed";
        Logger::warn("KMA DNS lookup failed", TAG);
        return false;
    }

    _kmaAddress = resolved;
    _kmaAddressResolvedMs = millis();
    serviceWatchdog();
    return true;
}

bool WeatherClient::fetchKmaCurrentStep() {
    _snapshot.status = "kma current refresh";
    _snapshot.fetching = true;
    const String apiKey = configManager.getWeatherKmaApiKey();
    if (apiKey.length() == 0) {
        _snapshot.status = "kma api key missing";
        return false;
    }

    const String basePath = "/api/typ02/openApi/VilageFcstInfoService_2.0";

    WiFiClient client;
    client.setTimeout(KMA_CONNECT_TIMEOUT_MS);

    if (!client.connect(_kmaAddress, KMA_API_PORT)) {
        _snapshot.status = "kma connect failed";
        _kmaAddressResolvedMs = 0;
        return false;
    }
    serviceWatchdog();

    const String path = basePath + "/getUltraSrtNcst?pageNo=1&numOfRows=10&dataType=JSON&base_date=" +
                        _pendingNcstDate + "&base_time=" + _pendingNcstTime + "&nx=" + String(_pendingNx) + "&ny=" +
                        String(_pendingNy) + "&authKey=" + apiKey;
    client.setTimeout(1600);
    client.print(F("GET "));
    client.print(path);
    client.print(F(" HTTP/1.0\r\nHost: "));
    client.print(KMA_API_HOST);
    client.print(F("\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n"));

    BoundedHttpReader response(client, serviceWatchdog);
    const char* failureReason = nullptr;
    const bool currentParsed = response.begin() &&
        parseKmaCurrentStream(response, _pendingCurrentTemperature, _pendingCurrentRain,
                              _pendingCurrentHumidity, _pendingCurrentPty, &failureReason);
    client.stop();
    serviceWatchdog();

    if (!currentParsed) {
        _snapshot.status = String("kma current: ") + (failureReason != nullptr ? failureReason : response.errorName());
        logKmaResponseFailure("current", response, failureReason);
        return false;
    }

    return true;
}

WeatherClient::StepResult WeatherClient::fetchKmaForecastStep() {
    _snapshot.status = "kma forecast refresh";
    _snapshot.fetching = true;
    const String apiKey = configManager.getWeatherKmaApiKey();
    if (apiKey.length() == 0) {
        _snapshot.status = "kma api key missing";
        return StepResult::Failed;
    }

    const String basePath = "/api/typ02/openApi/VilageFcstInfoService_2.0";
    const String path = basePath + "/getUltraSrtFcst?pageNo=1&numOfRows=60&dataType=JSON&base_date=" +
                        _pendingUltraDate + "&base_time=" + _pendingUltraTime + "&nx=" + String(_pendingNx) +
                        "&ny=" + String(_pendingNy) + "&authKey=" + apiKey;

    WiFiClient forecastClient;
    forecastClient.setTimeout(KMA_CONNECT_TIMEOUT_MS);
    if (!forecastClient.connect(_kmaAddress, KMA_API_PORT)) {
        _snapshot.status = "kma forecast connect failed";
        _kmaAddressResolvedMs = 0;
        ++_forecastAttempt;
        serviceWatchdog();
        if (_forecastAttempt < 2) {
            _snapshot.status = "kma forecast retry queued";
            return StepResult::Continue;
        }
        return StepResult::Failed;
    }
    serviceWatchdog();

    forecastClient.setTimeout(2500);
    forecastClient.print(F("GET "));
    forecastClient.print(path);
    forecastClient.print(F(" HTTP/1.0\r\nHost: "));
    forecastClient.print(KMA_API_HOST);
    forecastClient.print(F("\r\nAccept-Encoding: identity\r\nConnection: close\r\n\r\n"));
    BoundedHttpReader response(forecastClient, serviceWatchdog);
    std::array<WeatherClient::ForecastEntry, KMA_FORECAST_BUFFER_COUNT> forecast{};
    const char* failureReason = nullptr;
    const bool forecastParsed = response.begin() && parseKmaForecastStream(response, forecast, &failureReason);
    forecastClient.stop();
    serviceWatchdog();

    if (!forecastParsed) {
        _snapshot.status = "kma forecast response invalid or timed out";
        logKmaResponseFailure("forecast", response, failureReason);
        ++_forecastAttempt;
        if (_forecastAttempt < 2) {
            _snapshot.status = "kma forecast retry queued";
            return StepResult::Continue;
        }
        return StepResult::Failed;
    }

    const tm nowKst = kstNowTm();
    const time_t currentHour = makeKstHourTimestamp(nowKst);
    const int currentSky = currentSkyForHour(forecast, _snapshot, currentHour, time(nullptr));

    _snapshot.currentTime = currentHour;
    _snapshot.currentTemperature = _pendingCurrentTemperature;
    _snapshot.currentRain = _pendingCurrentRain;
    _snapshot.currentPrecipitation = _pendingCurrentRain;
    _snapshot.currentPrecipitationProbability = -1.0F;
    _snapshot.currentHumidity = _pendingCurrentHumidity;
    _snapshot.currentCloudCover = 0.0F;
    _snapshot.currentVisibility = 0.0F;
    _snapshot.currentWeatherCode =
        _pendingCurrentPty != 0
            ? mapKmaWeatherCode(3, _pendingCurrentPty)
            : mapKmaWeatherCode(currentSky >= 0 ? currentSky : 3, 0);
    _snapshot.isRaining = _pendingCurrentRain > 0.0F || _pendingCurrentPty != 0;
    _snapshot.utcOffsetSeconds = 9L * 60L * 60L;
    _snapshot.timezone = "Asia/Seoul";

    for (auto& entry : _snapshot.forecast) {
        entry = WeatherClient::ForecastEntry{};
    }
    _snapshot.forecast[0].hasTemperature = true;
    _snapshot.forecast[0].sky = static_cast<int8_t>(currentSky);
    _snapshot.forecast[0].timestamp = currentHour;
    _snapshot.forecast[0].temperature = _pendingCurrentTemperature;
    _snapshot.forecast[0].rain = _pendingCurrentRain;
    _snapshot.forecast[0].precipitation = _pendingCurrentRain;
    _snapshot.forecast[0].humidity = _pendingCurrentHumidity;
    _snapshot.forecast[0].weatherCode = _snapshot.currentWeatherCode;

    size_t outputIndex = 1;
    for (const auto& entry : forecast) {
        if (!entry.hasTemperature || entry.timestamp <= currentHour) {
            continue;
        }
        _snapshot.forecast[outputIndex] = entry;
        ++outputIndex;
        if (outputIndex >= WEATHER_SNAPSHOT_FORECAST_COUNT) {
            break;
        }
    }

    _snapshot.hasData = true;
    _snapshot.stale = false;
    _lastSuccessfulRefreshMs = millis();
    _snapshot.lastUpdated = time(nullptr);
    _snapshot.status = "ok";
    _snapshot.source = "KMA APIHub";

    Logger::info("Weather updated from KMA APIHub", TAG);
    return StepResult::Success;
}

void WeatherClient::fetchKmaDailyHighStep() {
    const tm nowKst = kstNowTm();
    const String today = formatKstDate(nowKst);
    const tm base = latestKmaVilageBaseTm(nowKst);
    const String baseDate = formatKstDate(base);
    const String baseTime = formatHourMinute(base, 0);
    const String baseKey = baseDate + baseTime;
    if (_snapshot.hasTodayHighTemperature && _snapshot.todayHighDate == today && _highBaseKey == baseKey) {
        _dailyHighRetryPending = false;
        _dailyHighFailures = 0;
        if (_refreshPhase == RefreshPhase::DailyHighRetry) _snapshot.status = "ok";
        return;
    }

    float temperature = 0.0F;
    String highDate;
    if (fetchKmaDailyHighTemperature(_kmaAddress, configManager.getWeatherKmaApiKey(), today, baseDate, baseTime,
                                   _pendingNx, _pendingNy, temperature, highDate)) {
        _snapshot.hasTodayHighTemperature = true;
        _snapshot.todayHighTemperature = temperature;
        _snapshot.todayHighDate = highDate;
        _highBaseKey = baseKey;
        _dailyHighRetryPending = false;
        _dailyHighFailures = 0;
        _snapshot.status = "ok";
    } else {
        _snapshot.status = "ok; daily high unavailable";
        _kmaAddressResolvedMs = 0;
        scheduleDailyHighRetry();
    }
}

void WeatherClient::scheduleDailyHighRetry() {
    _dailyHighRetryPending = true;
    _dailyHighFailures = std::min<uint8_t>(3, _dailyHighFailures + 1);
    _nextDailyHighRetryMs = millis() + WEATHER_DAILY_HIGH_RETRY_MS * _dailyHighFailures;
}

void WeatherClient::finishKmaRefresh(bool ok) {
    _snapshot.fetching = false;
    _refreshPhase = RefreshPhase::Idle;
    if (ok) {
        if (_failures > 0) Logger::warn("Weather recovered automatically", TAG);
        _failures = 0;
        ++_successfulRefreshes;
    } else {
        _failures = std::min<uint8_t>(5, _failures + 1);
        ++_failedRefreshes;
        // Refresh DNS after failed transactions; do not pin an unresponsive backend for 6h.
        _kmaAddressResolvedMs = 0;
    }
    const unsigned long retryDelayMs = std::min<unsigned long>(5UL * 60000UL,
        (_snapshot.hasData ? WEATHER_STALE_RETRY_MS : WEATHER_INITIAL_RETRY_MS) << (_failures > 0 ? _failures - 1 : 0));
    _nextRefreshMs = millis() + (ok ? nextKmaStableRefreshDelayMs() : retryDelayMs);
    if (_refreshRequested) {
        _refreshRequested = false;
        _nextRefreshMs = millis();
    }
    if (ok && (configManager.isClockEnabled() || configManager.isWeatherEnabled())) {
        DisplayManager::invalidateWeather();
        DisplayManager::drawClock();
    }
}

bool WeatherClient::fetchForecast() {
    if (startKmaRefresh()) {
        return true;
    }

    _refreshPhase = RefreshPhase::Idle;
    _snapshot.fetching = false;
    const unsigned long nowMs = millis();
    if (Timing::due(nowMs, _nextRefreshMs)) {
        _nextRefreshMs = nowMs + WEATHER_INITIAL_RETRY_MS;
    }
    return false;
}
