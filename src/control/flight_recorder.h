#ifndef ALOOP_FLIGHT_RECORDER_H
#define ALOOP_FLIGHT_RECORDER_H

#include "midi_msg.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <type_traits>
#include <vector>

#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

namespace aloop {

enum class FlightKind : uint8_t {
    Nothing, Began, SourceOpens, SourceCloses, Touch, HoldRanOut, CommandSent, Handled, PortalSays, ClockSays, AllLetGo, SelfTestRuns,
    CommandTaken = 32, NoteTaken, ArmLead, FramesLost, TempoHeard, RouteChanged, KitTaken, PerformanceAdopted, LoopsReturned,
    Block = 64, StateSum, Moment
};

struct FlightRecord {
    uint32_t frameLow = 0;
    uint16_t frameHigh = 0;
    FlightKind kind = FlightKind::Nothing;
    uint8_t from = 0;
    uint8_t said[8] = {};

    uint64_t frame() const { return (uint64_t)frameHigh << 32 | frameLow; }
};
static_assert(sizeof(FlightRecord) == 16 && std::is_trivially_copyable_v<FlightRecord>);

inline FlightRecord flightRecord(uint64_t frame, FlightKind kind, int from) {
    FlightRecord r;
    r.frameLow = (uint32_t)frame;
    r.frameHigh = (uint16_t)(frame >> 32);
    r.kind = kind;
    r.from = (uint8_t)from;
    return r;
}

constexpr uint8_t kPlayedByTheMap = 0x80;
inline FlightRecord touchRecord(uint64_t frame, int source, const MidiMsg& m, int lane, int64_t agoMicros, bool byTheMap = false) {
    FlightRecord r = flightRecord(frame, FlightKind::Touch, source);
    const uint32_t ago = (uint32_t)std::clamp<int64_t>(agoMicros, 0, 0xffffff);
    const uint8_t said[8] = { m.type, m.channel, m.d1, m.d2, (uint8_t)(lane | (byTheMap ? kPlayedByTheMap : 0)), (uint8_t)ago, (uint8_t)(ago >> 8), (uint8_t)(ago >> 16) };
    std::memcpy(r.said, said, sizeof said);
    return r;
}
inline MidiMsg touchOf(const FlightRecord& r) { return MidiMsg{ r.said[0], r.said[1], r.said[2], r.said[3] }; }
inline int laneOf(const FlightRecord& r) { return r.said[4] & ~kPlayedByTheMap; }
inline bool playedByTheMap(const FlightRecord& r) { return (r.said[4] & kPlayedByTheMap) != 0; }
inline int64_t agoOf(const FlightRecord& r) { return r.said[5] | r.said[6] << 8 | r.said[7] << 16; }

inline FlightRecord handledRecord(uint64_t frame, FlightKind cause, int64_t rawMicros) {
    FlightRecord r = flightRecord(frame, FlightKind::Handled, (int)cause);
    std::memcpy(r.said, &rawMicros, sizeof rawMicros);
    return r;
}
inline int64_t momentOf(const FlightRecord& r) {
    int64_t micros;
    std::memcpy(&micros, r.said, sizeof micros);
    return micros;
}

enum class FlightDoor : uint8_t { Cable, Radio, NoCable };
inline FlightRecord sourceRecord(uint64_t frame, FlightKind kind, int source, FlightDoor door = FlightDoor::Cable, int firstMomentKey = -1, bool firstMovesAreOnlyPlaces = false) {
    FlightRecord r = flightRecord(frame, kind, source);
    r.said[0] = (uint8_t)door;
    r.said[1] = (uint8_t)(firstMomentKey < 0 ? 255 : firstMomentKey);
    r.said[2] = firstMovesAreOnlyPlaces ? 1 : 0;
    return r;
}

inline FlightRecord dialRecord(uint64_t frame, int dial, uint16_t value) {
    FlightRecord r = flightRecord(frame, FlightKind::PortalSays, dial);
    std::memcpy(r.said, &value, sizeof value);
    return r;
}

inline FlightRecord commandRecord(uint64_t frame, FlightKind kind, int command, int looper, float target) {
    FlightRecord r = flightRecord(frame, kind, 0);
    r.said[0] = (uint8_t)command;
    r.said[1] = (uint8_t)looper;
    std::memcpy(r.said + 4, &target, sizeof target);
    return r;
}

class FlightRing {
public:
    static constexpr char kMagic[8] = { 'M', 'C', '4', '2', '0', 'F', 'L', 'T' };
    static constexpr uint32_t kVersion = 1;
    static constexpr uint32_t kPressesKept = 1u << 16;
    static constexpr uint32_t kHeardKept = 1u << 16;
    static constexpr uint32_t kBlocksKept = 1u << 18;
    static constexpr uint32_t kBlocksKeptInLittleMemory = 1u << 16;

    struct Head {
        char magic[8];
        uint32_t version, capacity, sampleRate, recordBytes;
        std::atomic<uint64_t> written;
        uint8_t spare[32];
    };
    static_assert(sizeof(Head) == 64 && std::atomic<uint64_t>::is_always_lock_free);

    FlightRing() = default;
    FlightRing(const FlightRing&) = delete;
    FlightRing& operator=(const FlightRing&) = delete;
    ~FlightRing() { if (m_head) ::munmap(m_head, bytesOf(m_head->capacity)); }

    bool open(const std::string& path, uint32_t capacity, uint32_t sampleRate) {
        if (m_head || path.empty() || capacity == 0 || (capacity & (capacity - 1)) != 0) return false;
        std::rename(path.c_str(), before(path).c_str());
        const int fd = ::open(path.c_str(), O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        if (fd < 0) return false;
        const bool room = ::posix_fallocate(fd, 0, (off_t)bytesOf(capacity)) == 0;
        void* const at = room ? ::mmap(nullptr, bytesOf(capacity), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_POPULATE, fd, 0) : MAP_FAILED;
        ::close(fd);
        if (at == MAP_FAILED) { ::unlink(path.c_str()); return false; }
        ::mlock(at, bytesOf(capacity));
        Head* const head = static_cast<Head*>(at);
        head->version = kVersion;
        head->capacity = capacity;
        head->sampleRate = sampleRate;
        head->recordBytes = sizeof(FlightRecord);
        std::memcpy(head->magic, kMagic, sizeof kMagic);
        m_records = reinterpret_cast<FlightRecord*>(static_cast<char*>(at) + sizeof(Head));
        m_head = head;
        return true;
    }
    bool on() const { return m_head != nullptr; }
    uint64_t written() const { return m_head ? m_head->written.load(std::memory_order_relaxed) : 0; }

    void note(const FlightRecord& r) {
        if (!m_head) return;
        const uint64_t at = m_head->written.load(std::memory_order_relaxed);
        m_records[at & (m_head->capacity - 1)] = r;
        m_head->written.store(at + 1, std::memory_order_release);
    }

    static std::string before(const std::string& path) { return path + "-before"; }

    static bool read(const std::string& path, std::vector<FlightRecord>& out) {
        out.clear();
        const int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
        if (fd < 0) return false;
        struct stat is {};
        const bool sized = ::fstat(fd, &is) == 0 && (size_t)is.st_size > sizeof(Head);
        void* const at = sized ? ::mmap(nullptr, (size_t)is.st_size, PROT_READ, MAP_SHARED, fd, 0) : MAP_FAILED;
        ::close(fd);
        if (at == MAP_FAILED) return false;
        const Head* const head = static_cast<const Head*>(at);
        const uint32_t capacity = head->capacity;
        const bool whole = std::memcmp(head->magic, kMagic, sizeof kMagic) == 0 && head->version == kVersion && head->recordBytes == sizeof(FlightRecord) && capacity != 0 && (capacity & (capacity - 1)) == 0
            && bytesOf(capacity) == (size_t)is.st_size;
        if (whole) {
            const FlightRecord* const records = reinterpret_cast<const FlightRecord*>(static_cast<const char*>(at) + sizeof(Head));
            const uint64_t end = head->written.load(std::memory_order_acquire), begin = end > capacity ? end - capacity : 0;
            for (uint64_t i = begin; i < end; i++) out.push_back(records[i & (capacity - 1)]);
            std::atomic_thread_fence(std::memory_order_acquire);
            const uint64_t since = head->written.load(std::memory_order_relaxed), kept = since + 1 > capacity ? since + 1 - capacity : 0;
            if (kept > begin) out.erase(out.begin(), out.begin() + (long)std::min<uint64_t>(kept - begin, out.size()));
        }
        ::munmap(const_cast<void*>(at), (size_t)is.st_size);
        return whole;
    }

private:
    static size_t bytesOf(uint32_t capacity) { return sizeof(Head) + (size_t)capacity * sizeof(FlightRecord); }

    Head* m_head = nullptr;
    FlightRecord* m_records = nullptr;
};

inline std::atomic<uint64_t>& flightFrame() {
    static std::atomic<uint64_t> firstOfTheBlock{ 0 };
    return firstOfTheBlock;
}

inline std::string flightPath(const char* ring) {
    const char* const pool = std::getenv("ALOOP_SHARED_POOL");
    return pool && *pool ? std::string(pool) + "-flight-" + ring : std::string();
}

inline FlightRing& pressesInFlight() {
    static FlightRing ring;
    return ring;
}
inline FlightRing& heardInFlight() {
    static FlightRing ring;
    return ring;
}
inline FlightRing& blocksInFlight() {
    static FlightRing ring;
    return ring;
}

}

#endif
