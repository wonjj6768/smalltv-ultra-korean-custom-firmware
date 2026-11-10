#pragma once
#include "Arduino.h"
inline void settimeofday_cb(std::function<void(bool)> callback) { timeCallback = std::move(callback); }
