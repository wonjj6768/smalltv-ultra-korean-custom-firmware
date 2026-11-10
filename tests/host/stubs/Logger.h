#pragma once
class Logger {
   public:
    static void info(const char*, const char* = nullptr) {}
    static void warn(const char*, const char* = nullptr) {}
    static void error(const char*, const char* = nullptr) {}
};
