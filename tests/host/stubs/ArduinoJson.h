#pragma once
struct JsonField { template<class T> void operator=(const T&) {} };
struct JsonObject { JsonField operator[](const char*) { return {}; } };
struct JsonArray { template<class T> T add() { return {}; } };
