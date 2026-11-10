#pragma once
#include "Arduino.h"
constexpr uint16_t LCD_WHITE = 65535, LCD_BLACK = 0;
struct DisplayManager {
    static inline bool active = false;
    static inline unsigned suppressed = 0, restored = 0;
    static void setUpdateActive(bool value) { active = value; value ? ++suppressed : ++restored; }
    static void pauseClock(uint32_t) {}
    static void drawTextWrapped(int, int, const String&, int, uint16_t, uint16_t, bool) {}
    static void clearScreen() {}
    static void drawLoadingBar(float, int) {}
};
