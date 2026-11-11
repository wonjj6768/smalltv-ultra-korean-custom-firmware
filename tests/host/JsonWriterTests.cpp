#include "TestSupport.h"
#define HEX 16 // Arduino Print.h also defines this macro.
#include "web/BufferedJsonWriter.h"
#include <ArduinoJson.h>
#include <algorithm>
#include <cstring>
#include <string>

struct CountingSink {
    std::string body;
    size_t chunks = 0;
    size_t maximumChunk = 0;
    void sendContent(const char* data, size_t size) {
        CHECK(size > 0 && size <= 256); // A zero HTTP chunk terminates the response.
        body.append(data, size);
        maximumChunk = std::max(maximumChunk, size);
        ++chunks;
    }
};

static void tests() {
    CountingSink empty;
    BufferedJsonWriter<CountingSink> emptyWriter(empty);
    emptyWriter.flush();
    CHECK(empty.chunks == 0);
    emptyWriter.quoted("", 0);
    emptyWriter.flush();
    emptyWriter.flush();
    CHECK(empty.body == "\"\"" && empty.chunks == 1);

    // Decode with the real production JSON library, including embedded NUL,
    // every JSON control character, quotes/backslashes and Korean UTF-8.
    std::string original;
    for (unsigned c = 0; c < 32; ++c) original += static_cast<char>(c);
    original += "\"\\/ 서울 날씨 \x7f";
    original += std::string(2048, 'a');
    CountingSink escaped;
    BufferedJsonWriter<CountingSink> writer(escaped);
    writer.append("{\"value\":");
    writer.quoted(original.data(), original.size());
    writer.append("}");
    writer.flush();
    JsonDocument document;
    CHECK(!deserializeJson(document, escaped.body));
    const JsonString decoded = document["value"].as<JsonString>();
    CHECK(decoded.size() == original.size());
    CHECK(std::memcmp(decoded.c_str(), original.data(), original.size()) == 0);
    CHECK(escaped.maximumChunk <= 256);

    // Exercise exact boundaries, partial final chunks and many tiny writes.
    for (size_t length : {0U, 1U, 255U, 256U, 257U, 511U, 512U, 513U, 8192U}) {
        for (size_t fragment : {1U, 17U, 256U, 1024U}) {
            std::string source;
            for (size_t i = 0; i < length; ++i) source += static_cast<char>('a' + i % 26);
            CountingSink sink;
            BufferedJsonWriter<CountingSink> fragmented(sink);
            for (size_t offset = 0; offset < length; offset += fragment) {
                fragmented.append(source.data() + offset, std::min(fragment, length - offset));
            }
            fragmented.flush();
            fragmented.flush();
            CHECK(sink.body == source);
            CHECK(sink.chunks == (length + 255) / 256);
        }
    }
}

int main() { return runTests(tests, "buffered HTTP JSON/UTF-8/control characters"); }
