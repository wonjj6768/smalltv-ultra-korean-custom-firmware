#include "TestSupport.h"
#include "runtime/Uptime.h"
#include "../../src/runtime/SystemHealth.cpp"
#include "../../src/display/ClockDashboardScene.cpp"

static void tests() {
    CHECK(Timing::due(100, 100));
    CHECK(!Timing::due(UINT32_MAX - 20, 40));
    CHECK(Timing::due(50, UINT32_MAX - 20));
    UptimeCounter uptime;
    for (uint64_t day = 0; day <= 65; ++day) uptime.tick(static_cast<uint32_t>(day * 86400000));
    CHECK(uptime.seconds(static_cast<uint32_t>(65ULL * 86400000)) == 65ULL * 86400);
    g_simMs = 1000;
    ESP.stack = 3000;
    SystemHealth::loop();
    ESP.heap = 10000; ESP.block = 8000; ESP.stack = 512; delay(1000); SystemHealth::loop();
    ESP.heap = 24000; ESP.block = 18000; ESP.stack = 2000; delay(1000); SystemHealth::loop();
    CHECK(SystemHealth::minimumHeap() == 10000 && SystemHealth::minimumBlock() == 8000);
    CHECK(SystemHealth::minimumUnusedStack() == 512);

    // HTTP document allocations can appear and disappear between one-second
    // loop samples. A diagnostic sample must include them without advancing time.
    ESP.heap = 7000; ESP.block = 6000; ESP.stack = 400;
    const auto requestMemory = SystemHealth::sampleMemory();
    CHECK(requestMemory.freeHeap == 7000 && requestMemory.maxFreeBlock == 6000 && requestMemory.unusedStack == 400);
    CHECK(SystemHealth::minimumHeap() <= requestMemory.freeHeap && SystemHealth::minimumBlock() <= requestMemory.maxFreeBlock);
    CHECK(SystemHealth::minimumUnusedStack() == 400);
    ESP.heap = 24000; ESP.block = 18000; ESP.stack = 2000;
    const auto recovered = SystemHealth::sampleMemory();
    CHECK(recovered.freeHeap == 24000 && recovered.maxFreeBlock == 18000);
    CHECK(SystemHealth::minimumHeap() == 7000 && SystemHealth::minimumBlock() == 6000);
    CHECK(SystemHealth::minimumUnusedStack() == 400);

    ClockDashboard::Input input;
    input.showClock = true; input.showWeather = true; input.validTime = true;
    input.now = utc(2026, 11, 11, 14, 59, 59);  // 23:59:59 in Korea
    input.weather.hasData = true;
    input.weather.currentTemperature = 30;
    input.weather.forecast[0].hasData = true;
    input.weather.forecast[0].temperature = 40;
    CHECK(ClockDashboard::buildScene(input).todayHighLabel == "↑--");
    input.weather.hasTodayHighTemperature = true;
    input.weather.todayHighTemperature = -5.4F;
    input.weather.todayHighDate = "20261111";
    CHECK(ClockDashboard::buildScene(input).todayHighLabel == "↑-5");
    ++input.now;
    CHECK(ClockDashboard::buildScene(input).todayHighLabel == "↑--");
    input.weather.todayHighDate = "20261112";
    CHECK(ClockDashboard::buildScene(input).todayHighLabel == "↑-5");
    input.validTime = false;
    CHECK(ClockDashboard::buildScene(input).todayHighLabel.empty());
}
int main() { return runTests(tests, "uptime/health/dashboard midnight"); }
