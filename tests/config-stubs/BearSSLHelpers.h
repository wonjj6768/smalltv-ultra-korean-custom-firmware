#pragma once
#include "Arduino.h"
// The key derivation algorithm itself is unchanged and provided by BearSSL on
// the device. The adapter only supplies deterministic bytes for storage tests.
struct br_sha256_context { std::array<uint8_t,32> state{}; };
inline void br_sha256_init(br_sha256_context* ctx) { ctx->state.fill(0); }
inline void br_sha256_update(br_sha256_context* ctx, const void* data, size_t length) {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i=0;i<length;++i) ctx->state[i%32] ^= bytes[i] + static_cast<uint8_t>(i);
}
inline void br_sha256_out(const br_sha256_context* ctx, void* out) { std::memcpy(out, ctx->state.data(), 32); }
