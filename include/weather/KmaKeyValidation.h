// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <ArduinoJson.h>
#include "weather/BoundedHttpReader.h"

struct KmaKeyValidationResult {
    uint16_t httpStatus = 0;
    bool valid = false;
    String resultCode;
    String resultMessage;
};

inline KmaKeyValidationResult readKmaKeyValidation(Client& client, void (*service)()) {
    KmaKeyValidationResult result;
    BoundedHttpReader response(client, service);
    const bool headersOk = response.begin();
    result.httpStatus = response.statusCode();
    if (!headersOk) { result.resultMessage = F("HTTP response rejected"); return result; }
    // Keep only the response header; the forecast body can contain many rows.
    JsonDocument filter;
    filter["response"]["header"]["resultCode"] = true;
    filter["response"]["header"]["resultMsg"] = true;
    JsonDocument document;
    const auto error = deserializeJson(document, response, DeserializationOption::Filter(filter),
                                       DeserializationOption::NestingLimit(8));
    bool trailing = false;
    int value;
    while ((value = response.read()) >= 0)
        if (!isspace(static_cast<unsigned char>(value))) trailing = true;
    if (error || !response.complete() || trailing) {
        result.resultMessage = error ? error.c_str() : "Incomplete or invalid response";
        return result;
    }
    result.resultCode = document["response"]["header"]["resultCode"] | "";
    result.resultMessage = document["response"]["header"]["resultMsg"] | "";
    result.valid = result.resultCode == "00";
    if (result.resultCode.isEmpty()) result.resultMessage = F("Missing KMA response header");
    return result;
}
