#pragma once
#include "Arduino.h"
#include <map>
#include <limits>
namespace TestFilesystem {
inline std::map<std::string,std::string> files;
inline bool mountable = true, renameFails = false;
inline size_t writeLimit = std::numeric_limits<size_t>::max();
inline unsigned fileWrites = 0;
}
class File {
   public:
    File() = default;
    explicit File(std::string* data) : _data(data) {}
    explicit operator bool() const { return _data != nullptr; }
    size_t size() const { return _data ? _data->size() : 0; }
    int read() { return _data && _offset < _data->size() ? static_cast<uint8_t>((*_data)[_offset++]) : -1; }
    size_t readBytes(char* bytes, size_t length) {
        size_t done = 0; while (done < length) { const int value = read(); if (value < 0) break; bytes[done++] = value; } return done;
    }
    size_t write(const uint8_t* bytes, size_t length) {
        if (!_data) return 0;
        const size_t count = std::min(length, TestFilesystem::writeLimit);
        _data->append(reinterpret_cast<const char*>(bytes), count); return count;
    }
    void flush() {}
    void close() { _data = nullptr; }
   private:
    std::string* _data = nullptr;
    size_t _offset = 0;
};
struct TestLittleFS {
    bool begin() { return TestFilesystem::mountable; }
    File open(const char* name, const char* mode) {
        if (!TestFilesystem::mountable) return {};
        if (mode[0] == 'w') { ++TestFilesystem::fileWrites; auto& value = TestFilesystem::files[name]; value.clear(); return File(&value); }
        auto it = TestFilesystem::files.find(name); return it == TestFilesystem::files.end() ? File() : File(&it->second);
    }
    File open(const String& name, const char* mode) { return open(name.c_str(), mode); }
    bool remove(const String& name) { return TestFilesystem::files.erase(name.c_str()) != 0; }
    bool rename(const char* from, const char* to) {
        if (TestFilesystem::renameFails || !TestFilesystem::files.count(from)) return false;
        TestFilesystem::files[to] = std::move(TestFilesystem::files[from]); TestFilesystem::files.erase(from); return true;
    }
};
inline TestLittleFS LittleFS;
