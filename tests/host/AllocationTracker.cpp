// Track ordinary C++ allocations in the host renderer. This measures object
// lifetime in production code, not the ESP8266 allocator or radio/SDK memory.
#include "AllocationTracker.h"
#include <atomic>
#include <cstdlib>
#include <cstdint>
#include <new>

namespace {
struct alignas(std::max_align_t) Header { size_t bytes; };
std::atomic<size_t> liveBytes{0}, liveCount{0};
void* allocate(size_t bytes) {
    if (bytes > SIZE_MAX - sizeof(Header)) throw std::bad_alloc();
    auto* header = static_cast<Header*>(std::malloc(sizeof(Header) + (bytes ? bytes : 1)));
    if (!header) throw std::bad_alloc();
    header->bytes = bytes;
    liveBytes.fetch_add(bytes, std::memory_order_relaxed);
    liveCount.fetch_add(1, std::memory_order_relaxed);
    return header + 1;
}
void release(void* pointer) noexcept {
    if (!pointer) return;
    auto* header = static_cast<Header*>(pointer) - 1;
    liveBytes.fetch_sub(header->bytes, std::memory_order_relaxed);
    liveCount.fetch_sub(1, std::memory_order_relaxed);
    std::free(header);
}
}
void* operator new(size_t bytes) { return allocate(bytes); }
void* operator new[](size_t bytes) { return allocate(bytes); }
void operator delete(void* pointer) noexcept { release(pointer); }
void operator delete[](void* pointer) noexcept { release(pointer); }
void operator delete(void* pointer, size_t) noexcept { release(pointer); }
void operator delete[](void* pointer, size_t) noexcept { release(pointer); }
void* operator new(size_t bytes, const std::nothrow_t&) noexcept { try { return allocate(bytes); } catch (...) { return nullptr; } }
void* operator new[](size_t bytes, const std::nothrow_t&) noexcept { try { return allocate(bytes); } catch (...) { return nullptr; } }
void operator delete(void* pointer, const std::nothrow_t&) noexcept { release(pointer); }
void operator delete[](void* pointer, const std::nothrow_t&) noexcept { release(pointer); }
namespace HostAllocations {
size_t outstandingBytes() { return liveBytes.load(std::memory_order_relaxed); }
size_t outstandingCount() { return liveCount.load(std::memory_order_relaxed); }
}
