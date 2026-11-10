#pragma once
#include "Arduino.h"
#include "Client.h"
#include "IPAddress.h"
#include <deque>

class WiFiClient : public Client {
   public:
    static inline std::deque<std::string> responses;
    static inline std::function<std::string(const std::string&)> provider;
    static inline unsigned requests = 0;
    static inline unsigned active = 0;
    static inline unsigned maxActive = 0;
    static inline bool connectOk = true;
    WiFiClient() { ++active; maxActive = std::max(maxActive, active); }
    ~WiFiClient() override { --active; }
    void setTimeout(unsigned long) {}
    bool connect(IPAddress, uint16_t) { return connectOk; }
    void print(const char* value) { request += value; }
    void print(const String& value) { request += value.c_str(); }
    int available() override { prepare(); return static_cast<int>(response.size() - offset); }
    int read() override { return available() ? static_cast<unsigned char>(response[offset++]) : -1; }
    bool connected() override { return available() != 0; }
    void stop() { offset = response.size(); }
   private:
    void prepare() {
        if (prepared || request.find("\r\n\r\n") == std::string::npos) return;
        prepared = true;
        ++requests;
        if (!responses.empty()) { response = responses.front(); responses.pop_front(); }
        else if (provider) response = provider(request);
    }
    bool prepared = false;
    std::string request;
    std::string response;
    size_t offset = 0;
};
