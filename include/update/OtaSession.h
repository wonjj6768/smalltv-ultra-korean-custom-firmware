// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "runtime/Timing.h"
#include "update/ImageVerifier.h"

namespace FirmwareUpdate {
enum class State : uint8_t { Idle, Receiving, Validated, Committed, Failed };
enum class Error : uint8_t { None, Busy, Metadata, Space, Format, Length, Checksum, Begin, Write, Commit,
                             Timeout, Cancelled, MultipleFiles, NoFile };
class Backend {
   public:
    virtual ~Backend() = default;
    virtual bool begin(size_t capacity, Kind kind, const char* md5) = 0;
    virtual size_t write(const uint8_t* data, size_t length) = 0;
    virtual bool commit() = 0;
    virtual void abort() = 0;
};

// The HTTP file END event only validates. Commit is delayed until the complete
// multipart request has been parsed, so a second file or broken final boundary
// cannot queue a partially received/replaced image for boot.
class OtaSession {
   public:
    static constexpr uint32_t MAX_DURATION_MS = 5 * 60 * 1000;
    static constexpr uint32_t MAX_IDLE_MS = 15000;
    static constexpr uint32_t RESTART_DELAY_MS = 1500;
    explicit OtaSession(Backend& backend) : _backend(backend) {}
    static bool validMd5(const char* md5) {
        if (!md5) return false;
        size_t length = 0;
        while (md5[length]) {
            const char c = md5[length++];
            if (length > 32 || !((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'))) return false;
        }
        return length == 32;
    }
    bool begin(Kind kind, size_t capacity, size_t expectedSize, const char* md5,
               uint32_t filesystemSize, uint32_t now, const char* requiredMarker = nullptr) {
        if (busy()) return false;
        _kind = kind; _error = Error::None; _bytes = 0; _total = expectedSize; _capacity = capacity;
        _started = _lastData = now; _restartScheduled = false; _state = State::Idle;
        if (capacity <= 4096 || (expectedSize && expectedSize >= capacity)) return fail(Error::Space);
        const bool hasMd5 = md5 && md5[0];
        if ((hasMd5 && !validMd5(md5)) || (kind == Kind::FilesystemGzip && (!expectedSize || !hasMd5)))
            return fail(Error::Metadata);
        _verifier.reset(kind, capacity - 1, expectedSize, filesystemSize, requiredMarker);
        _open = _backend.begin(capacity, kind, hasMd5 ? md5 : nullptr);
        if (!_open) return fail(Error::Begin);
        _state = State::Receiving;
        return true;
    }
    bool write(const uint8_t* data, size_t length, uint32_t now) {
        if (_state != State::Receiving) return false;
        if (expired(now)) return fail(Error::Timeout);
        if (!length) return true;
        if (!_verifier.add(data, length)) return fail(imageError(_verifier.error()));
        if (_backend.write(data, length) != length) return fail(Error::Write);
        _bytes += length; _lastData = now;
        return true;
    }
    bool fileEnd(size_t transportBytes, uint32_t now) {
        if (_state != State::Receiving) return false;
        if (expired(now)) return fail(Error::Timeout);
        if (transportBytes != _bytes) return fail(Error::Length);
        const auto result = _verifier.finish();
        if (result != ImageError::None) return fail(imageError(result));
        _state = State::Validated; _lastData = now;
        return true;
    }
    bool finishRequest(uint32_t now) {
        if (_state != State::Validated) return false;
        if (expired(now)) return fail(Error::Timeout);
        if (!_backend.commit()) return fail(Error::Commit);
        _open = false; _state = State::Committed;
        return true;
    }
    void cancel(Error reason = Error::Cancelled) { if (_state != State::Committed) fail(reason); }
    bool expired(uint32_t now) const {
        return (_state == State::Receiving || _state == State::Validated) &&
            (Timing::elapsed(now, _started) >= MAX_DURATION_MS || Timing::elapsed(now, _lastData) >= MAX_IDLE_MS);
    }
    void scheduleRestart(uint32_t now) {
        if (_state == State::Committed && !_restartScheduled) {
            _restartAt = now + RESTART_DELAY_MS; _restartScheduled = true;
        }
    }
    bool restartDue(uint32_t now) const { return _restartScheduled && Timing::due(now, _restartAt); }
    bool restartPending() const { return _restartScheduled; }
    bool busy() const { return _state == State::Receiving || _state == State::Validated || _state == State::Committed; }
    State state() const { return _state; }
    Error error() const { return _error; }
    Kind kind() const { return _kind; }
    size_t bytes() const { return _bytes; }
    size_t total() const { return _total; }
    size_t capacity() const { return _capacity; }
   private:
    static Error imageError(ImageError error) {
        if (error == ImageError::Length) return Error::Length;
        if (error == ImageError::Checksum) return Error::Checksum;
        return Error::Format;
    }
    bool fail(Error reason) {
        // A completed image remains pending even if another HTTP request fails.
        if (_state == State::Committed) return false;
        if (_open) { _backend.abort(); _open = false; }
        _error = reason; _state = State::Failed; _restartScheduled = false;
        return false;
    }
    Backend& _backend;
    ImageVerifier _verifier;
    Kind _kind = Kind::Firmware;
    State _state = State::Idle;
    Error _error = Error::None;
    size_t _bytes = 0, _total = 0, _capacity = 0;
    uint32_t _started = 0, _lastData = 0, _restartAt = 0;
    bool _open = false, _restartScheduled = false;
};
}  // namespace FirmwareUpdate
