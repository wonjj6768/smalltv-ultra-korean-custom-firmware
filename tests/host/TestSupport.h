#pragma once
#include <Arduino.h>
#include <cstdio>
#include <ctime>
#include <stdexcept>
#include <string>

inline uint64_t g_simMs = 0;
inline std::time_t g_epoch = 0;
inline unsigned checks = 0;
#define CHECK(condition) do { ++checks; if (!(condition)) throw std::runtime_error( \
    std::string(__FILE__) + ":" + std::to_string(__LINE__) + " " #condition); } while (false)

inline std::time_t test_time(std::time_t* result) {
    const auto now = g_epoch + static_cast<std::time_t>(g_simMs / 1000);
    if (result) *result = now;
    return now;
}
inline std::time_t utc(int year, int month, int day, int hour = 0, int minute = 0, int second = 0) {
    std::tm value{};
    value.tm_year = year - 1900; value.tm_mon = month - 1; value.tm_mday = day;
    value.tm_hour = hour; value.tm_min = minute; value.tm_sec = second;
#ifdef _WIN32
    return _mkgmtime(&value);
#else
    return timegm(&value);
#endif
}
inline void setUtc(std::time_t now) { g_epoch = now - static_cast<std::time_t>(g_simMs / 1000); }
inline int runTests(void (*tests)(), const char* name) {
    try { tests(); std::printf("PASS %s (%u checks)\n", name, checks); return 0; }
    catch (const std::exception& e) { std::fprintf(stderr, "FAIL %s: %s\n", name, e.what()); return 1; }
}
