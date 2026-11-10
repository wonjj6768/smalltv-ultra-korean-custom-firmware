#pragma once
#include <functional>
#include <vector>
inline std::vector<std::function<bool()>> testRecurrent;
inline bool testScheduleFails = false;
inline bool schedule_recurrent_function_us(std::function<bool()> callback, unsigned) {
    if (testScheduleFails) return false;
    testRecurrent.push_back(std::move(callback)); return true;
}
inline void runRecurrent() {
    for (size_t i = 0; i < testRecurrent.size();) {
        if (!testRecurrent[i]()) testRecurrent.erase(testRecurrent.begin() + i); else ++i;
    }
}
