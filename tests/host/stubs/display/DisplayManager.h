#pragma once
#include "Arduino.h"
static constexpr int LCD_WHITE = 0xffff;
static constexpr int LCD_BLACK = 0;
static constexpr int ONE_LINE_SPACE = 20;
class DisplayManager {
   public:
    static inline int invalidations = 0;
    static void update() {}
    static void applyConfiguredBrightness() {}
    static void invalidateWeather() { ++invalidations; }
    static void drawClock() {}
    static void pauseClock(uint32_t) {}
    static void clearScreen() {}
    template<class... Args> static void drawTextWrapped(Args...) {}
    static void drawLoadingBar(float, int) {}
};
