#include "TestSupport.h"
struct QuietSerial {
    void print(const char*) {}
    void println(const char*) {}
};
static QuietSerial Serial;
#include "../../lib/Logger/Logger.cpp"

static void tests() {
    Logger::clearLogs();
    g_simMs = UINT32_MAX - 10000ULL;
    Logger::warn("old");
    delay(1000);
    Logger::warn("new");
    delay(86400000UL - 1000);
    Logger::expireLogs();
    CHECK(Logger::getLogCount() == 1);
    CHECK(std::strstr(Logger::getLogEntry(0), "new") != nullptr);
    Logger::warn("after expiry");
    CHECK(Logger::getLogCount() == 2);
    CHECK(std::strstr(Logger::getLogEntry(1), "after expiry") != nullptr);
    delay(86400000UL);
    Logger::expireLogs();
    CHECK(Logger::getLogCount() == 0);
    for (unsigned i = 0; i < 25; ++i) Logger::warn("ring");
    CHECK(Logger::getLogCount() == 20);
    CHECK(Logger::getLogEntry(19) != nullptr);
    Logger::clearLogs();
}
int main() { return runTests(tests, "logger/24h-expiry/rollover"); }
