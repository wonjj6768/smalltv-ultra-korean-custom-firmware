#pragma once
struct TestLittleFS {
    bool modernUpdater = true;
    bool exists(const char*) const { return modernUpdater; }
};
inline TestLittleFS LittleFS;
