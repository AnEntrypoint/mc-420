#include "rt_arena.h"

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <new>
#include <sys/mman.h>

namespace aloop {
namespace rtarena {

namespace {

constexpr int kMinShift = 5;
constexpr int kMaxShift = 22;
constexpr int kClasses = kMaxShift - kMinShift + 1;
constexpr size_t kHeader = 16;

struct Header {
    uint32_t cls;
    uint32_t offset;
    uint64_t pad;
};
static_assert(sizeof(Header) == kHeader, "arena header must stay 16 bytes");

struct FreeNode { FreeNode* next; };

std::atomic<uint8_t*> g_base{nullptr};
size_t g_size = 0;
size_t g_bump = 0;
FreeNode* g_free[kClasses] = {};
std::atomic<FreeNode*> g_deferred{nullptr};
std::atomic<uint64_t> g_fallbacks{0};
std::atomic<uint64_t> g_allocs{0};
std::atomic<size_t> g_used{0};
thread_local bool t_active = false;

int classFor(size_t total) {
    if (total <= ((size_t)1 << kMinShift)) return 0;
    const int shift = 64 - __builtin_clzll((unsigned long long)(total - 1));
    return shift > kMaxShift ? -1 : shift - kMinShift;
}

bool owns(const void* p) {
    const uint8_t* b = (const uint8_t*)p;
    const uint8_t* base = g_base.load(std::memory_order_acquire);
    return base && b >= base && b < base + g_size;
}

void pushFree(uint8_t* block, uint32_t cls) {
    FreeNode* n = (FreeNode*)block;
    n->next = g_free[cls];
    g_free[cls] = n;
}

void drainDeferred() {
    FreeNode* n = g_deferred.exchange(nullptr, std::memory_order_acquire);
    while (n) {
        FreeNode* next = n->next;
        uint8_t* block = (uint8_t*)n;
        Header h;
        std::memcpy(&h, block + sizeof(FreeNode), sizeof h);
        pushFree(block, h.cls);
        n = next;
    }
}

void* arenaAlloc(size_t n, size_t align) {
    if (align < kHeader) align = kHeader;
    size_t total = n + kHeader + (align > kHeader ? align : 0);
    int cls = classFor(total);
    if (cls < 0) return nullptr;
    size_t blockSize = (size_t)1 << (cls + kMinShift);
    uint8_t* block;
    if (g_free[cls]) {
        block = (uint8_t*)g_free[cls];
        g_free[cls] = g_free[cls]->next;
    } else {
        if (g_bump + blockSize > g_size) return nullptr;
        block = g_base.load(std::memory_order_relaxed) + g_bump;
        g_bump += blockSize;
    }
    uintptr_t start = (uintptr_t)block + kHeader;
    uintptr_t p = (start + (align - 1)) & ~(uintptr_t)(align - 1);
    Header h{(uint32_t)cls, (uint32_t)(p - (uintptr_t)block), 0};
    std::memcpy((void*)(p - kHeader), &h, sizeof h);
    g_used.fetch_add(blockSize, std::memory_order_relaxed);
    g_allocs.fetch_add(1, std::memory_order_relaxed);
    return (void*)p;
}

void arenaFree(void* p) {
    Header h;
    std::memcpy(&h, (uint8_t*)p - kHeader, sizeof h);
    uint8_t* block = (uint8_t*)p - h.offset;
    g_used.fetch_sub((size_t)1 << (h.cls + kMinShift), std::memory_order_relaxed);
    if (t_active) {
        pushFree(block, h.cls);
        return;
    }
    std::memcpy(block + sizeof(FreeNode), &h, sizeof h);
    FreeNode* n = (FreeNode*)block;
    FreeNode* head = g_deferred.load(std::memory_order_relaxed);
    do {
        n->next = head;
    } while (!g_deferred.compare_exchange_weak(head, n, std::memory_order_release, std::memory_order_relaxed));
}

void* allocate(size_t n, size_t align) {
    if (t_active && g_base.load(std::memory_order_acquire)) {
        if (void* p = arenaAlloc(n, align)) return p;
        g_fallbacks.fetch_add(1, std::memory_order_relaxed);
    }
    if (align > alignof(std::max_align_t)) {
        size_t rounded = (n + align - 1) / align * align;
        void* p = std::aligned_alloc(align, rounded ? rounded : align);
        if (!p) throw std::bad_alloc();
        return p;
    }
    void* p = std::malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}

void release(void* p) {
    if (!p) return;
    if (owns(p)) arenaFree(p);
    else std::free(p);
}

}

bool init(size_t bytes) {
    if (g_base.load(std::memory_order_acquire)) return true;
    void* m = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (m == MAP_FAILED) return false;
    std::memset(m, 0, bytes);
    mlock(m, bytes);
    g_size = bytes;
    g_base.store((uint8_t*)m, std::memory_order_release);
    return true;
}

size_t capacity() { return g_size; }
size_t used() { return g_used.load(std::memory_order_relaxed); }
uint64_t fallbacks() { return g_fallbacks.load(std::memory_order_relaxed); }
uint64_t allocations() { return g_allocs.load(std::memory_order_relaxed); }

Scope::Scope() : m_prev(t_active) {
    t_active = true;
    drainDeferred();
}

Scope::~Scope() { t_active = m_prev; }

}
}

void* operator new(std::size_t n) { return aloop::rtarena::allocate(n, alignof(std::max_align_t)); }
void* operator new[](std::size_t n) { return aloop::rtarena::allocate(n, alignof(std::max_align_t)); }
void* operator new(std::size_t n, std::align_val_t a) { return aloop::rtarena::allocate(n, (size_t)a); }
void* operator new[](std::size_t n, std::align_val_t a) { return aloop::rtarena::allocate(n, (size_t)a); }
void* operator new(std::size_t n, const std::nothrow_t&) noexcept {
    try { return aloop::rtarena::allocate(n, alignof(std::max_align_t)); } catch (...) { return nullptr; }
}
void* operator new[](std::size_t n, const std::nothrow_t&) noexcept {
    try { return aloop::rtarena::allocate(n, alignof(std::max_align_t)); } catch (...) { return nullptr; }
}
void operator delete(void* p) noexcept { aloop::rtarena::release(p); }
void operator delete[](void* p) noexcept { aloop::rtarena::release(p); }
void operator delete(void* p, std::size_t) noexcept { aloop::rtarena::release(p); }
void operator delete[](void* p, std::size_t) noexcept { aloop::rtarena::release(p); }
void operator delete(void* p, std::align_val_t) noexcept { aloop::rtarena::release(p); }
void operator delete[](void* p, std::align_val_t) noexcept { aloop::rtarena::release(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { aloop::rtarena::release(p); }
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept { aloop::rtarena::release(p); }
void operator delete(void* p, const std::nothrow_t&) noexcept { aloop::rtarena::release(p); }
void operator delete[](void* p, const std::nothrow_t&) noexcept { aloop::rtarena::release(p); }
