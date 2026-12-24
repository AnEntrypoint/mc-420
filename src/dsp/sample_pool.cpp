#include "sample_pool.h"

#if defined(__linux__)
#include <cerrno>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <unistd.h>
#ifndef MCL_ONFAULT
#define MCL_ONFAULT 4
#endif
#endif
#include <cstdio>
#include <cstdlib>
#include <new>
#include <fstream>
#include <string>

namespace aloop {

namespace {

constexpr size_t kChunkBytes = sizeof(float) * (size_t)SamplePool::kChunkSamples;
constexpr uint64_t kSharedPoolMagic = 0x4c4f4f504f4f4c41ull;
constexpr uint32_t kSharedLayoutVersion = 1;
constexpr size_t kJournalSlotHeaderBytes = 64;
constexpr size_t kLargestJournalSlotBytes = (size_t)1 << 30;
constexpr int kJournalSlots = 2;

struct SharedLayout {
    uint64_t magic;
    uint32_t layoutVersion;
    uint32_t headerBytes;
    uint32_t chunkSamples;
    uint32_t chunkCount;
    uint64_t journalSlotBytes;
    uint64_t journalSlotStride;
    uint64_t fileBytes;
};
static_assert(sizeof(SharedLayout) == 48, "the shared layout has no padding, so its checksum covers only written bytes");

struct SharedHeader {
    SharedLayout layout;
    uint32_t layoutCrc;
    uint32_t unusedAfterCrc;
    uint64_t generation;
};

struct JournalSlotHeader {
    uint64_t sequence;
    uint64_t payloadBytes;
    uint32_t crc;
    uint32_t unusedAfterCrc;
};
static_assert(sizeof(JournalSlotHeader) <= kJournalSlotHeaderBytes, "the slot header fits before the payload");

struct Crc32Table {
    uint32_t entry[256];
};

constexpr Crc32Table makeCrc32Table() {
    Crc32Table t{};
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int k = 0; k < 8; k++) c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        t.entry[i] = c;
    }
    return t;
}

constexpr Crc32Table kCrc32 = makeCrc32Table();

uint32_t crc32Extend(uint32_t crc, const void* data, size_t bytes) {
    const uint8_t* p = static_cast<const uint8_t*>(data);
    uint32_t c = ~crc;
    for (size_t i = 0; i < bytes; i++) c = kCrc32.entry[(c ^ p[i]) & 0xFFu] ^ (c >> 8);
    return ~c;
}

uint32_t journalCrc(uint64_t sequence, uint64_t payloadBytes, const uint8_t* payload) {
    uint32_t crc = crc32Extend(0, &sequence, sizeof sequence);
    crc = crc32Extend(crc, &payloadBytes, sizeof payloadBytes);
    return crc32Extend(crc, payload, (size_t)payloadBytes);
}

size_t roundUp(size_t value, size_t multiple) { return (value + multiple - 1) / multiple * multiple; }

#if defined(__linux__)
void* mapLockingOnlyOnFault(size_t bytes, int flags, int fd, bool futureLocked) {
    const bool onFault = futureLocked && mlockall(MCL_FUTURE | MCL_ONFAULT) == 0;
    void* p = mmap(nullptr, bytes, PROT_READ | PROT_WRITE, flags, fd, 0);
    if (onFault) mlockall(MCL_FUTURE);
    return p;
}

struct SharedGeometry {
    size_t headerBytes;
    size_t dataBytes;
    size_t journalOffset;
    size_t journalSlotStride;
    size_t fileBytes;
};

SharedGeometry sharedGeometry(size_t chunkCount, size_t journalSlotBytes, size_t pageBytes) {
    SharedGeometry g;
    g.headerBytes = roundUp(sizeof(SharedHeader), pageBytes);
    g.dataBytes = chunkCount * kChunkBytes;
    g.journalOffset = roundUp(g.headerBytes + g.dataBytes, pageBytes);
    g.journalSlotStride = roundUp(kJournalSlotHeaderBytes + journalSlotBytes, kJournalSlotHeaderBytes);
    g.fileBytes = roundUp(g.journalOffset + kJournalSlots * g.journalSlotStride, pageBytes);
    return g;
}

SharedLayout expectedLayout(const SharedGeometry& g, uint32_t chunkCount, size_t journalSlotBytes) {
    SharedLayout l;
    std::memset(&l, 0, sizeof l);
    l.magic = kSharedPoolMagic;
    l.layoutVersion = kSharedLayoutVersion;
    l.headerBytes = (uint32_t)g.headerBytes;
    l.chunkSamples = (uint32_t)SamplePool::kChunkSamples;
    l.chunkCount = chunkCount;
    l.journalSlotBytes = journalSlotBytes;
    l.journalSlotStride = g.journalSlotStride;
    l.fileBytes = g.fileBytes;
    return l;
}

bool enoughFreeSpace(int fd, size_t fileBytes, size_t alreadyAllocated) {
    struct statvfs vfs;
    if (fstatvfs(fd, &vfs) != 0) return true;
    const unsigned long long available = (unsigned long long)vfs.f_bavail * (unsigned long long)vfs.f_frsize;
    const size_t missing = fileBytes > alreadyAllocated ? fileBytes - alreadyAllocated : 0;
    return (unsigned long long)missing <= available;
}

bool refuseShared(int fd, const char* path, const char* why) {
    fprintf(stderr, "[pool] %s: %s, using private memory (loops will not survive a restart)\n", path, why);
    if (fd >= 0) close(fd);
    return false;
}
#endif

}

size_t SamplePool::chunkCountFor(size_t bytes) {
    size_t count = bytes / kChunkBytes;
    if (count == 0) count = 1;
    if (count >= (size_t)kNone) count = (size_t)kNone - 1;
    return count;
}

bool SamplePool::init(size_t bytes, bool futureLocked, size_t journalSlotBytes) {
    const char* sharedPath = std::getenv(kSharedPathVariable);
    if (sharedPath && *sharedPath) return initShared(sharedPath, bytes, futureLocked, journalSlotBytes);
    return initPrivate(bytes, futureLocked);
}

bool SamplePool::initPrivate(size_t bytes, bool futureLocked) {
    destroy();
    const size_t count = chunkCountFor(bytes);
    m_mapBytes = count * kChunkBytes;
#if defined(__linux__)
    void* p = mapLockingOnlyOnFault(m_mapBytes, MAP_PRIVATE | MAP_ANONYMOUS, -1, futureLocked);
    if (p != MAP_FAILED) {
        m_base = static_cast<float*>(p);
        m_mapping = p;
        m_mapped = true;
    }
#else
    (void)futureLocked;
#endif
    if (!m_base) {
        m_base = new (std::nothrow) float[count * (size_t)kChunkSamples];
        if (!m_base) { m_mapBytes = 0; return false; }
        m_mapped = false;
    }
    startAllFree((uint32_t)count);
    return true;
}

bool SamplePool::initShared(const char* path, size_t bytes, bool futureLocked, size_t journalSlotBytes) {
    destroy();
#if defined(__linux__)
    if (path && *path && attachShared(path, chunkCountFor(bytes), futureLocked, journalSlotBytes)) return true;
#else
    (void)path;
    (void)journalSlotBytes;
#endif
    return initPrivate(bytes, futureLocked);
}

#if defined(__linux__)
bool SamplePool::attachShared(const char* path, size_t count, bool futureLocked, size_t journalSlotBytes) {
    if (journalSlotBytes > kLargestJournalSlotBytes) return refuseShared(-1, path, "journal slot too large");
    const int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) return refuseShared(-1, path, std::strerror(errno));
    if (flock(fd, LOCK_EX | LOCK_NB) != 0) {
        const bool held = errno == EWOULDBLOCK;
        return refuseShared(fd, path, held ? "held by another live process" : std::strerror(errno));
    }
    struct stat st;
    if (fstat(fd, &st) != 0) return refuseShared(fd, path, std::strerror(errno));
    if (!S_ISREG(st.st_mode) || st.st_uid != geteuid()) return refuseShared(fd, path, "not a regular file of this user");
    if ((st.st_mode & 077) != 0 && fchmod(fd, 0600) != 0) return refuseShared(fd, path, std::strerror(errno));

    const long page = sysconf(_SC_PAGESIZE);
    const SharedGeometry g = sharedGeometry(count, journalSlotBytes, page > 0 ? (size_t)page : 4096);
    const SharedLayout want = expectedLayout(g, (uint32_t)count, journalSlotBytes);

    SharedHeader stored;
    std::memset(&stored, 0, sizeof stored);
    const bool headerRead = pread(fd, &stored, sizeof stored, 0) == (ssize_t)sizeof stored;
    const bool checksumOk = headerRead && stored.layoutCrc == crc32Extend(0, &stored.layout, sizeof stored.layout);
    const bool layoutSame = checksumOk && std::memcmp(&stored.layout, &want, sizeof want) == 0;
    const bool resumed = layoutSame && (uint64_t)st.st_size == g.fileBytes;
    const char* freshReason = st.st_size == 0 ? "new file" : !checksumOk ? "header checksum mismatch" : "size or layout changed";

    size_t allocated = (size_t)st.st_blocks * 512u;
    if (!resumed) {
        if (ftruncate(fd, 0) != 0) return refuseShared(fd, path, std::strerror(errno));
        allocated = 0;
    }
    if (!enoughFreeSpace(fd, g.fileBytes, allocated)) return refuseShared(fd, path, "not enough room on its filesystem");
    if (!resumed && ftruncate(fd, (off_t)g.fileBytes) != 0) return refuseShared(fd, path, std::strerror(errno));

    void* p = mapLockingOnlyOnFault(g.fileBytes, MAP_SHARED, fd, futureLocked);
    if (p == MAP_FAILED) return refuseShared(fd, path, std::strerror(errno));

    uint8_t* mapping = static_cast<uint8_t*>(p);
    SharedHeader* header = reinterpret_cast<SharedHeader*>(mapping);
    uint64_t generation = 1;
    if (resumed) {
        generation = __atomic_load_n(&header->generation, __ATOMIC_RELAXED) + 1;
    } else {
        header->layout = want;
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
        header->layoutCrc = crc32Extend(0, &want, sizeof want);
    }
    __atomic_store_n(&header->generation, generation, __ATOMIC_RELEASE);

    m_mapping = p;
    m_mapBytes = g.fileBytes;
    m_mapped = true;
    m_base = reinterpret_cast<float*>(mapping + g.headerBytes);
    m_sharedFd = fd;
    m_resumed = resumed;
    m_generation = generation;
    m_journal = mapping + g.journalOffset;
    m_journalSlotBytes = journalSlotBytes;
    m_journalSlotStride = g.journalSlotStride;
    scanJournal();
    startAllFree((uint32_t)count);
    if (resumed)
        fprintf(stderr, "[pool] %s resumed: generation %llu, journal sequence %llu\n", path,
                (unsigned long long)m_generation, (unsigned long long)m_recoveredJournalSequence);
    else
        fprintf(stderr, "[pool] %s fresh (%s): generation 1\n", path, freshReason);
    return true;
}
#endif

void SamplePool::startAllFree(uint32_t count) {
    m_count = count;
    m_next = new std::atomic<uint32_t>[count];
    m_owners = new std::atomic<uint32_t>[count]();
    for (uint32_t i = 0; i < m_count; i++) m_next[i].store(i + 1 < m_count ? i + 1 : kNone, std::memory_order_relaxed);
    m_head.store(0, std::memory_order_release);
    m_free.store(m_count, std::memory_order_relaxed);
    m_exhausted.store(0, std::memory_order_relaxed);
}

void SamplePool::rebuildFreeList() {
    uint32_t head = kNone;
    uint32_t free = 0;
    for (uint32_t i = m_count; i-- > 0;) {
        if (m_owners[i].load(std::memory_order_relaxed) != 0) continue;
        m_next[i].store(head, std::memory_order_relaxed);
        head = i;
        free++;
    }
    const uint64_t tag = (m_head.load(std::memory_order_relaxed) >> 32) + 1;
    m_free.store(free, std::memory_order_relaxed);
    m_head.store(tag << 32 | head, std::memory_order_release);
}

bool SamplePool::adopt(const uint32_t* chunks, size_t count) {
    if (!m_owners || m_free.load(std::memory_order_relaxed) != m_count) return false;
    for (size_t i = 0; i < count; i++)
        if (chunks[i] != kNone && chunks[i] >= m_count) return false;
    for (size_t i = 0; i < count; i++)
        if (chunks[i] != kNone) m_owners[chunks[i]].fetch_add(1, std::memory_order_relaxed);
    rebuildFreeList();
    return true;
}

bool SamplePool::journalSlotValid(int slot, uint64_t* sequence, size_t* bytes) const {
    const uint8_t* at = journalSlot(slot);
    const JournalSlotHeader* h = reinterpret_cast<const JournalSlotHeader*>(at);
    const uint64_t seq = __atomic_load_n(&h->sequence, __ATOMIC_ACQUIRE);
    if (seq == 0) return false;
    const uint64_t length = h->payloadBytes;
    if (length > m_journalSlotBytes) return false;
    if (h->crc != journalCrc(seq, length, at + kJournalSlotHeaderBytes)) return false;
    *sequence = seq;
    *bytes = (size_t)length;
    return true;
}

void SamplePool::scanJournal() {
    m_journalCurrentSlot = -1;
    m_recoveredJournalSequence = 0;
    for (int s = 0; s < kJournalSlots; s++) {
        uint64_t seq = 0;
        size_t bytes = 0;
        if (journalSlotValid(s, &seq, &bytes) && seq > m_recoveredJournalSequence) {
            m_recoveredJournalSequence = seq;
            m_journalCurrentSlot = s;
        }
    }
    m_journalNextSequence = m_recoveredJournalSequence + 1;
}

SamplePool::JournalRecovery SamplePool::recoverJournal(void* out, size_t capacity) const {
    JournalRecovery best;
    if (!m_journal) return best;
    int bestSlot = -1;
    for (int s = 0; s < kJournalSlots; s++) {
        uint64_t seq = 0;
        size_t bytes = 0;
        if (journalSlotValid(s, &seq, &bytes) && seq > best.sequence) {
            best.sequence = seq;
            best.bytes = bytes;
            bestSlot = s;
        }
    }
    if (bestSlot < 0 || best.bytes > capacity) return JournalRecovery{};
    if (best.bytes) std::memcpy(out, journalSlot(bestSlot) + kJournalSlotHeaderBytes, best.bytes);
    best.found = true;
    return best;
}

bool SamplePool::publishJournal(const void* payload, size_t bytes) {
    if (!m_journal || bytes > m_journalSlotBytes || (bytes && !payload)) return false;
    const int target = m_journalCurrentSlot == 0 ? 1 : 0;
    uint8_t* at = journalSlot(target);
    JournalSlotHeader* h = reinterpret_cast<JournalSlotHeader*>(at);
    const uint64_t sequence = m_journalNextSequence;
    __atomic_store_n(&h->sequence, (uint64_t)0, __ATOMIC_RELAXED);
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
    if (bytes) std::memcpy(at + kJournalSlotHeaderBytes, payload, bytes);
    h->payloadBytes = bytes;
    h->crc = journalCrc(sequence, bytes, at + kJournalSlotHeaderBytes);
    __atomic_store_n(&h->sequence, sequence, __ATOMIC_RELEASE);
    m_journalCurrentSlot = target;
    m_journalNextSequence = sequence + 1;
    return true;
}

void SamplePool::populate() {
#if defined(__linux__)
    if (!m_mapped || !m_mapping) return;
    if (m_sharedFd >= 0) {
        const int reserved = posix_fallocate(m_sharedFd, 0, (off_t)m_mapBytes);
        if (reserved != 0)
            fprintf(stderr, "[pool] shared pool pages not reserved (%s): a full /dev/shm would fault a write\n", std::strerror(reserved));
    }
    m_locked = mlock(m_mapping, m_mapBytes) == 0;
#endif
}

void SamplePool::destroy() {
    if (m_base) {
#if defined(__linux__)
        if (m_mapped) {
            if (m_locked) munlock(m_mapping, m_mapBytes);
            munmap(m_mapping, m_mapBytes);
        } else {
            delete[] m_base;
        }
#else
        delete[] m_base;
#endif
    }
#if defined(__linux__)
    if (m_sharedFd >= 0) close(m_sharedFd);
#endif
    delete[] m_next;
    delete[] m_owners;
    m_base = nullptr;
    m_mapping = nullptr;
    m_next = nullptr;
    m_owners = nullptr;
    m_mapBytes = 0;
    m_mapped = false;
    m_locked = false;
    m_count = 0;
    m_head.store(kNone, std::memory_order_relaxed);
    m_free.store(0, std::memory_order_relaxed);
    m_sharedFd = -1;
    m_resumed = false;
    m_generation = 0;
    m_recoveredJournalSequence = 0;
    m_journal = nullptr;
    m_journalSlotBytes = 0;
    m_journalSlotStride = 0;
    m_journalCurrentSlot = -1;
    m_journalNextSequence = 1;
}

namespace {
size_t g_requestedPoolBytes = 0;
bool g_futureLocked = false;
size_t g_journalSlotBytes = SamplePool::kJournalSlotBytes;
}

void samplePoolConfigure(size_t bytes, bool futureLocked, size_t journalSlotBytes) {
    g_requestedPoolBytes = bytes;
    g_futureLocked = futureLocked;
    g_journalSlotBytes = journalSlotBytes;
}

SamplePool& samplePool() {
    static SamplePool pool;
    static const bool ready = pool.init(g_requestedPoolBytes ? g_requestedPoolBytes : samplePoolDefaultBytes(), g_futureLocked, g_journalSlotBytes);
    (void)ready;
    return pool;
}

size_t samplePoolDefaultBytes() {
    constexpr size_t kMiB = 1024u * 1024u;
    constexpr size_t kFloor = 8 * kMiB;
    constexpr size_t kCeiling = 256 * kMiB;
    size_t totalKb = 0;
    std::ifstream mi("/proc/meminfo");
    std::string key;
    size_t value = 0;
    std::string unit;
    while (mi >> key >> value >> unit) {
        if (key == "MemTotal:") { totalKb = value; break; }
    }
    if (totalKb == 0) return 64 * kMiB;
    size_t want = totalKb * 1024u / 100u * 35u;
    if (want < kFloor) want = kFloor;
    if (want > kCeiling) want = kCeiling;
    return want;
}

}
