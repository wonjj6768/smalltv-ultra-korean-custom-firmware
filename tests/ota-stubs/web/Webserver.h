#pragma once
#include "Arduino.h"
#include "ESP8266WiFi.h"
#include <map>
enum HTTPUploadStatus { UPLOAD_FILE_START, UPLOAD_FILE_WRITE, UPLOAD_FILE_END, UPLOAD_FILE_ABORTED };
enum HTTPMethod { HTTP_GET, HTTP_POST };
struct HTTPUpload {
    HTTPUploadStatus status = UPLOAD_FILE_START;
    String filename;
    size_t currentSize = 0, totalSize = 0;
    uint8_t buf[2048]{};
};
struct TestRawWebserver {
    HTTPUpload current;
    WiFiClient connection;
    int code = 0;
    String body;
    std::map<String, String> headers;
    std::map<String, std::function<void()>> routes;
    HTTPUpload& upload() { return current; }
    WiFiClient& client() { return connection; }
    String header(const char* name) { return headers[name]; }
    void sendHeader(const char*, const char*) {}
    void send(int status, const char*, const String& value) { code = status; body = value; }
    void send_P(int status, const char*, const char* value) { send(status, "", value); }
    void on(const char* path, HTTPMethod, std::function<void()> action) { routes[path] = std::move(action); }
};
class Webserver {
   public:
    TestRawWebserver server;
    TestRawWebserver& raw() { return server; }
};
