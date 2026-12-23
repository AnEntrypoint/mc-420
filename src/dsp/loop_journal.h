#ifndef ALOOP_LOOP_JOURNAL_H
#define ALOOP_LOOP_JOURNAL_H

#include "event_wake.h"
#include "loop_balance.h"
#include "loop_engine.h"
#include "sample_pool.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <thread>
#include <type_traits>
#include <vector>

#include <pthread.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace aloop {

struct RestoredLoops {
    std::atomic<uint32_t> loops{0};
    std::atomic<uint32_t> playing{0};
    std::atomic<uint32_t> sidechain{0};
    std::atomic<long> masterLen{0};
    std::atomic<float> recordedBpm{0.0f};
    std::atomic<float> recordedBeats{0.0f};
    SharedLoopBalance balance;
    std::atomic<uint32_t> generation{0};
};

inline RestoredLoops& restoredLoops() {
    static RestoredLoops restored;
    return restored;
}

struct LoopJournalTiming {
    int64_t fewestFramesBetweenSnapshots = 4096;
    int64_t framesBetweenHeartbeats = 0;
};

class LoopJournal {
public:
    static constexpr int kLoopers = LoopEngine::kLoopers;
    static constexpr int kSlotsPerTake = (LoopEngine::kMaxLen + SamplePool::kChunkMask) >> SamplePool::kChunkShift;
    static constexpr int kRetireTracks = 2 * kLoopers;
    static constexpr int kSharesPerBlock = 2 * kSlotsPerTake;
    static constexpr uint32_t kMagic = 0x4e524a4cu;
    static constexpr uint32_t kFormat = 3;
    static_assert(LoopBalance::kLoops == kLoopers, "every looper has a place in the balance");
    static_assert(kRetireTracks <= 64, "every retire track has a bit in one 64-bit mask");
    static_assert(kLoopers <= 32, "every looper has a bit in one 32-bit mask");

    using Timing = LoopJournalTiming;

    struct Master {
        double phase = 0.0;
        double phaseSlope = 1.0;
        int64_t audioSampleCount = 0;
        double heardMicros = 0.0;
        float masterLen = 0.0f;
        float recordedBeats = 0.0f;
        float recordedBpm = 0.0f;
        float effSpeed = 1.0f;
        float manualSpeed = 1.0f;
        int masterLooper = 0;
    };

    struct Controls {
        double bpm = 0.0;
        double beats = 0.0;
        long masterLen = 0;
        int masterLooper = 0;
        uint32_t loops = 0;
        uint32_t playing = 0;
        uint32_t sidechain = 0;
        float volume[kLoopers] = {};
        float latencyBias[kLoopers] = {};
        LoopBalance balance;
    };

    enum class Recovery : uint8_t { NotTried, PrivatePool, NoJournal, Rejected, AdoptRefused, NoTakes, Restored };

    struct PayloadHead {
        uint32_t magic;
        uint32_t format;
        uint32_t loopers;
        uint32_t chunkSamples;
        uint32_t poolChunks;
        uint32_t sampleRate;
        uint32_t chunkEntries;
        int32_t masterLooper;
        uint64_t snapshot;
        int64_t audioSampleCount;
        double masterPhase;
        double phaseSlope;
        double heardMicros;
        float masterLen;
        float recordedBeats;
        float recordedBpm;
        float effSpeed;
        float manualSpeed;
        uint32_t settledLoopers;
        float allLoopsVolume;
        uint32_t spare;
    };

    struct PayloadLooper {
        uint32_t settled;
        uint32_t serial;
        int32_t tailEnd;
        uint32_t firstChunk;
        uint32_t chunkCount;
        float latencyBias;
        float play;
        float volume;
        float sidechain;
        uint32_t chunksHeld;
        double wlen;
        double rsm;
        double coff;
        double rposAtTop;
        double readPosition;
        double s;
        double v;
        float rideAt;
        float rideVolume;
        float rideTop;
        uint32_t rideJoined;
    };

    static_assert(sizeof(PayloadHead) == 104 && sizeof(PayloadLooper) == 112, "payload records carry no padding, so the journal CRC covers only written bytes");
    static_assert(std::is_trivially_copyable<PayloadHead>::value && std::is_trivially_copyable<PayloadLooper>::value, "payload records are plain data");

    static constexpr size_t kLoopersOffset = sizeof(PayloadHead);
    static constexpr size_t kChunksOffset = kLoopersOffset + (size_t)kLoopers * sizeof(PayloadLooper);
    static constexpr size_t kLargestChunkEntries = (size_t)kLoopers * (size_t)kSlotsPerTake;
    static constexpr size_t kLargestPayload = kChunksOffset + kLargestChunkEntries * sizeof(uint32_t);
    static_assert(kChunksOffset % sizeof(uint32_t) == 0, "chunk entries start on a word");
    static_assert(kLargestPayload <= SamplePool::kJournalSlotBytes, "the default journal slot holds every looper's whole chunk map");

    struct Decoded {
        PayloadHead head{};
        PayloadLooper looper[kLoopers]{};
        std::vector<uint32_t> chunks;
    };

    struct Stats {
        uint64_t snapshots = 0;
        uint64_t published = 0;
        uint64_t publishFailures = 0;
        uint64_t outboxBusy = 0;
        uint64_t shareBudgetDeferrals = 0;
        uint64_t spareTrackDeferrals = 0;
        uint64_t sharesTaken = 0;
    };

    LoopJournal(SamplePool& pool, int sampleRate, Timing timing = Timing{})
        : m_pool(pool), m_sampleRate(sampleRate), m_timing(timing) {
        if (m_timing.framesBetweenHeartbeats <= 0) m_timing.framesBetweenHeartbeats = sampleRate;
        m_enabled = pool.shared() && pool.journalSlotBytes() >= kLargestPayload;
        if (pool.shared() && !m_enabled)
            std::fprintf(stderr, "[journal] journal slot of %zu bytes is smaller than the %zu a full payload needs: loops will not survive a restart\n",
                         pool.journalSlotBytes(), kLargestPayload);
        if (!m_enabled) return;
        m_outbox.assign(kLargestPayload / sizeof(uint32_t), 0u);
        for (LoopEngine::StoredTake& h : m_held) h.track.reserve(&pool, LoopEngine::kMaxLen);
        for (LoopEngine::StoredTake& r : m_restore) r.track.reserve(&pool, LoopEngine::kMaxLen);
        for (PoolTrack& r : m_retire) r.reserve(&pool, LoopEngine::kMaxLen);
        m_spare.store(kRetireTracks == 64 ? ~0ull : (1ull << kRetireTracks) - 1ull, std::memory_order_relaxed);
    }

    LoopJournal(const LoopJournal&) = delete;
    LoopJournal& operator=(const LoopJournal&) = delete;
    virtual ~LoopJournal() { stop(); }

    bool enabled() const { return m_enabled; }
    Recovery recovery() const { return m_recovery; }
    const char* rejection() const { return m_rejection; }
    uint64_t recoveredSequence() const { return m_recoveredSequence; }
    bool restorePending() const { return m_restorePending; }
    const Controls& restoredControls() const { return m_restoredControls; }
    double restoredSessionBpm() const {
        return (double)m_restored.head.recordedBpm * (double)m_restored.head.effSpeed / manualSafe(m_restored.head.manualSpeed);
    }
    const PayloadHead& restoredHead() const { return m_restored.head; }
    bool restoredSettled(int looper) const { return m_restored.looper[looper].settled != 0; }
    const LoopEngine::StoredTake& restoredTake(int looper) const { return m_restore[looper]; }

    Stats stats() const {
        Stats s;
        s.snapshots = m_snapshots.load(std::memory_order_relaxed);
        s.published = m_published.load(std::memory_order_relaxed);
        s.publishFailures = m_publishFailures.load(std::memory_order_relaxed);
        s.outboxBusy = m_outboxBusy.load(std::memory_order_relaxed);
        s.shareBudgetDeferrals = m_shareBudgetDeferrals.load(std::memory_order_relaxed);
        s.spareTrackDeferrals = m_spareTrackDeferrals.load(std::memory_order_relaxed);
        s.sharesTaken = m_sharesTaken.load(std::memory_order_relaxed);
        return s;
    }

    static const char* decode(const void* bytes, size_t length, uint32_t poolChunks, int sampleRate, Decoded& out) {
        if (length < kChunksOffset) return "shorter than its head and looper records";
        const uint8_t* at = static_cast<const uint8_t*>(bytes);
        std::memcpy(&out.head, at, sizeof out.head);
        const PayloadHead& h = out.head;
        if (h.magic != kMagic || h.format != kFormat) return "another payload format";
        if (h.loopers != (uint32_t)kLoopers || h.chunkSamples != (uint32_t)SamplePool::kChunkSamples) return "another engine layout";
        if (h.poolChunks != poolChunks) return "another pool size";
        if (h.sampleRate != (uint32_t)sampleRate) return "another sample rate";
        if (h.chunkEntries > kLargestChunkEntries) return "more chunk entries than every looper can hold";
        if ((uint64_t)length != (uint64_t)kChunksOffset + (uint64_t)h.chunkEntries * sizeof(uint32_t)) return "length does not match its chunk entries";
        if (!finite(h.masterPhase) || !finite(h.phaseSlope) || !finite(h.heardMicros) || !finite(h.masterLen) || h.masterLen < 0.0f ||
            !finite(h.recordedBeats) || !finite(h.recordedBpm) || !finite(h.effSpeed) || !finite(h.manualSpeed) ||
            h.masterLooper < 0 || h.masterLooper >= kLoopers || h.audioSampleCount < 0)
            return "master out of range";
        out.chunks.assign((size_t)h.chunkEntries, SamplePool::kNone);
        if (h.chunkEntries) std::memcpy(out.chunks.data(), at + kChunksOffset, (size_t)h.chunkEntries * sizeof(uint32_t));
        std::vector<uint8_t> named((size_t)poolChunks, 0);
        uint32_t settledMask = 0;
        for (int lp = 0; lp < kLoopers; lp++) {
            PayloadLooper& L = out.looper[lp];
            std::memcpy(&L, at + kLoopersOffset + (size_t)lp * sizeof(PayloadLooper), sizeof L);
            if (!finite(L.play) || !finite(L.volume) || !finite(L.sidechain) || !finite(L.latencyBias)) return "looper controls out of range";
            if (L.settled == 0) {
                if (L.chunkCount != 0 || L.chunksHeld != 0) return "a looper without a take names chunks";
                continue;
            }
            if (L.settled != 1) return "a looper record is neither settled nor empty";
            settledMask |= 1u << lp;
            if (L.chunkCount > (uint32_t)kSlotsPerTake) return "a take's chunk map is out of range";
            if ((uint64_t)L.firstChunk + L.chunkCount > h.chunkEntries) return "a take's chunk map runs past the entries";
            if (!(L.wlen >= 1.0 && L.wlen <= (double)LoopEngine::kMaxLen)) return "a take's length is out of range";
            if (L.tailEnd < -1 || L.tailEnd >= LoopEngine::kMaxLen) return "a take's tail is out of range";
            if (!finite(L.rsm) || !finite(L.coff) || !finite(L.rposAtTop) || !finite(L.readPosition)) return "a take's position is not finite";
            if (!(L.s > 0.0) || !finite(L.s) || !(L.v > 0.0) || !finite(L.v)) return "a take's speeds are out of range";
            uint32_t held = 0;
            for (uint32_t k = 0; k < L.chunkCount; k++) {
                const uint32_t c = out.chunks[(size_t)L.firstChunk + k];
                if (c == SamplePool::kNone) continue;
                if (c >= poolChunks) return "a chunk index lies outside the pool";
                if (named[c]) return "a chunk is named twice";
                named[c] = 1;
                held++;
            }
            if ((held == 0 && L.chunkCount != 0) || held != L.chunksHeld) return "a take's chunk count does not match its map";
        }
        if (settledMask != h.settledLoopers) return "the settled mask does not match the looper records";
        return nullptr;
    }

    Recovery recover() {
        if (m_recovery != Recovery::NotTried) return m_recovery;
        if (!m_enabled) return m_recovery = Recovery::PrivatePool;
        std::vector<uint32_t> payload((m_pool.journalSlotBytes() + sizeof(uint32_t) - 1) / sizeof(uint32_t), 0u);
        const SamplePool::JournalRecovery found = m_pool.recoverJournal(payload.data(), payload.size() * sizeof(uint32_t));
        if (!found.found) return m_recovery = Recovery::NoJournal;
        m_recoveredSequence = found.sequence;
        m_rejection = decode(payload.data(), found.bytes, m_pool.totalChunks(), m_sampleRate, m_restored);
        if (m_rejection) {
            std::fprintf(stderr, "[journal] journal %llu rejected (%s): superseded, loops not restored\n",
                         (unsigned long long)found.sequence, m_rejection);
            supersede();
            return m_recovery = Recovery::Rejected;
        }
        std::vector<uint32_t> adopted;
        for (int lp = 0; lp < kLoopers; lp++) {
            const PayloadLooper& L = m_restored.looper[lp];
            if (!L.settled) continue;
            for (uint32_t k = 0; k < L.chunkCount; k++) {
                const uint32_t c = m_restored.chunks[(size_t)L.firstChunk + k];
                if (c == SamplePool::kNone) continue;
                adopted.push_back(c);
                adopted.push_back(c);
            }
        }
        if (m_restored.head.settledLoopers == 0) return m_recovery = Recovery::NoTakes;
        if (!m_pool.adopt(adopted.data(), adopted.size())) {
            m_rejection = "the pool handed out chunks before recovery";
            std::fprintf(stderr, "[journal] journal %llu not adopted (%s): superseded, loops not restored\n",
                         (unsigned long long)found.sequence, m_rejection);
            supersede();
            return m_recovery = Recovery::AdoptRefused;
        }
        Controls& c = m_restoredControls;
        c = Controls{};
        c.bpm = m_restored.head.recordedBpm;
        c.beats = m_restored.head.recordedBeats;
        c.masterLen = std::lround((double)m_restored.head.masterLen);
        c.masterLooper = m_restored.head.masterLooper;
        c.balance.allLoops = m_restored.head.allLoopsVolume;
        for (int lp = 0; lp < kLoopers; lp++) {
            const PayloadLooper& L = m_restored.looper[lp];
            const uint32_t bit = 1u << lp;
            c.volume[lp] = L.volume;
            c.latencyBias[lp] = L.latencyBias;
            c.balance.ride[(size_t)lp] = LoopRide{ L.rideAt, L.rideVolume, L.rideTop, L.rideJoined != 0 };
            if (L.play >= 0.5f) c.playing |= bit;
            if (L.sidechain >= 0.5f) c.sidechain |= bit;
            if (!L.settled) continue;
            c.loops |= bit;
            const uint32_t* map = m_restored.chunks.data() + L.firstChunk;
            LoopEngine::StoredTake& take = m_restore[lp];
            take.track.adoptChunkMap(map, (int)L.chunkCount);
            m_held[lp].track.adoptChunkMap(map, (int)L.chunkCount);
            m_held[lp].serial = L.serial;
            m_heldValid[lp] = true;
            take.serial = L.serial;
            take.silent = L.chunkCount == 0;
            take.tailEnd = L.tailEnd;
            take.wlen = L.wlen;
            take.rsm = L.rsm;
            take.coff = L.coff;
            take.rposAtTop = L.rposAtTop;
            take.s = L.s;
            take.v = L.v;
            take.latencyBias = L.latencyBias;
        }
        if (!c.balance.known()) c.balance = LoopBalance{};
        m_balance = c.balance;
        m_restorePending = true;
        std::fprintf(stderr, "[journal] journal %llu recovered: %d loops, %zu chunks adopted, master phase %.1f of %.0f at sample %lld\n",
                     (unsigned long long)found.sequence, popcount(c.loops), adopted.size() / 2,
                     m_restored.head.masterPhase, (double)m_restored.head.masterLen, (long long)m_restored.head.audioSampleCount);
        return m_recovery = Recovery::Restored;
    }

    int64_t framesSkippedUntil(double firstSampleHeardMicros) const {
        const double frames = (firstSampleHeardMicros - m_restored.head.heardMicros) * (double)m_sampleRate * 1e-6;
        if (!(frames > 1.0) || !finite(frames)) return 0;
        return (int64_t)std::llround(frames) - 1;
    }

    double firstBlockMasterPhase(int64_t framesSkipped) const {
        const PayloadHead& h = m_restored.head;
        const double advance = (double)h.effSpeed / manualSafe(h.manualSpeed);
        double phase = h.masterPhase + (double)framesSkipped * advance + h.phaseSlope;
        if (h.masterLen >= 0.5f) {
            phase = std::fmod(phase, (double)h.masterLen);
            if (phase < 0.0) phase += (double)h.masterLen;
        }
        return phase;
    }

    bool applyRestore(LoopEngine& engine, int64_t framesSkipped = 0) {
        if (!m_restorePending) return false;
        m_restorePending = false;
        const PayloadHead& h = m_restored.head;
        for (int lp = 0; lp < kLoopers; lp++) {
            if (!m_restored.looper[lp].settled) continue;
            engine.resumeTake(lp, m_restore[lp], m_restored.looper[lp].readPosition);
            m_restore[lp].track.clear();
            m_held[lp].serial = engine.takeSerial(lp);
        }
        engine.resumeMasterPhase(h.masterPhase);
        if (framesSkipped > 0) {
            const LoopEngine::Inputs held{ nullptr, nullptr, 0.0f, h.effSpeed, h.manualSpeed, h.masterLen, 0.0f, h.recordedBeats, 0.0f };
            engine.skip(framesSkipped, held);
        }
        RestoredLoops& shown = restoredLoops();
        shown.loops.store(m_restoredControls.loops, std::memory_order_relaxed);
        shown.playing.store(m_restoredControls.playing, std::memory_order_relaxed);
        shown.sidechain.store(m_restoredControls.sidechain, std::memory_order_relaxed);
        shown.masterLen.store(m_restoredControls.masterLen, std::memory_order_relaxed);
        shown.recordedBpm.store(h.recordedBpm, std::memory_order_relaxed);
        shown.recordedBeats.store(h.recordedBeats, std::memory_order_relaxed);
        shown.balance.write(m_restoredControls.balance);
        shown.generation.fetch_add(1, std::memory_order_release);
        m_dirty = true;
        return true;
    }

    void markChanged() { m_dirty = true; }

    void afterBlock(const LoopEngine& engine, const Master& master, int frames) {
        if (!m_enabled) return;
        m_framesSinceSnapshot += frames;
        if (!m_dirty) m_dirty = m_framesSinceSnapshot >= m_timing.framesBetweenHeartbeats || differs(engine, master);
        if (!m_dirty || m_framesSinceSnapshot < m_timing.fewestFramesBetweenSnapshots) return;
        if (m_outboxState.load(std::memory_order_acquire) != kOutboxEmpty) {
            m_outboxBusy.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (!holdEveryTake(engine)) return;
        writeOutbox(engine, master);
        remember(engine, master);
        m_dirty = false;
        m_framesSinceSnapshot = 0;
        m_snapshots.fetch_add(1, std::memory_order_relaxed);
        wake();
    }

    bool start() {
        if (!m_enabled) return false;
        if (m_thread.joinable()) return true;
        m_wakeFd = eventfd(0, EFD_CLOEXEC);
        if (m_wakeFd < 0) {
            std::fprintf(stderr, "[journal] eventfd failed (%s): loops will not survive a restart\n", std::strerror(errno));
            return false;
        }
        m_stopping.store(false, std::memory_order_relaxed);
        m_thread = std::thread([this] { publishUntilStopped(); });
        wake();
        return true;
    }

    void stop() {
        if (!m_thread.joinable()) return;
        m_stopping.store(true, std::memory_order_release);
        wake();
        m_thread.join();
        close(m_wakeFd);
        m_wakeFd = -1;
    }

protected:
    virtual bool publishPayload(const void* payload, size_t bytes) { return m_pool.publishJournal(payload, bytes); }

private:
    static constexpr int kOutboxEmpty = 0;
    static constexpr int kOutboxFilled = 1;
    static constexpr int kOutboxPublishing = 2;

    struct LooperSign {
        uint32_t serial = 0;
        bool settled = false;
        float play = 0.0f;
        float vol = 0.0f;
        float sidechain = 0.0f;
        float latencyBias = 0.0f;
    };

    static bool finite(double x) { return std::isfinite(x); }
    static double manualSafe(float manualSpeed) { return std::max(0.1, std::fabs((double)manualSpeed)); }
    static int popcount(uint32_t mask) { return __builtin_popcount(mask); }

    static LooperSign signOf(const LoopEngine& engine, int lp) {
        const LoopEngine::LooperControls c = engine.controlsOf(lp);
        LooperSign s;
        s.serial = engine.takeSerial(lp);
        s.settled = engine.takeState(lp) == LoopEngine::TakeState::Settled;
        s.play = c.play;
        s.vol = c.vol;
        s.sidechain = c.sidechainSrc;
        s.latencyBias = c.latencyBias;
        return s;
    }

    bool differs(const LoopEngine& engine, const Master& m) const {
        if (m.masterLen != m_signedMaster.masterLen || m.recordedBeats != m_signedMaster.recordedBeats ||
            m.recordedBpm != m_signedMaster.recordedBpm || m.effSpeed != m_signedMaster.effSpeed ||
            m.manualSpeed != m_signedMaster.manualSpeed || m.masterLooper != m_signedMaster.masterLooper)
            return true;
        if (liveLoopBalance().version() != m_balanceVersion) return true;
        for (int lp = 0; lp < kLoopers; lp++) {
            const LooperSign now = signOf(engine, lp);
            const LooperSign& was = m_signed[lp];
            if (now.settled != was.settled || now.serial != was.serial || now.play != was.play || now.vol != was.vol ||
                now.sidechain != was.sidechain || now.latencyBias != was.latencyBias)
                return true;
        }
        return false;
    }

    void remember(const LoopEngine& engine, const Master& m) {
        m_signedMaster = m;
        for (int lp = 0; lp < kLoopers; lp++) m_signed[lp] = signOf(engine, lp);
    }

    bool retireHeld(int lp) {
        const uint64_t spare = m_spare.load(std::memory_order_acquire);
        if (spare == 0) {
            m_spareTrackDeferrals.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        const int track = __builtin_ctzll(spare);
        const uint64_t bit = 1ull << track;
        m_spare.fetch_and(~bit, std::memory_order_relaxed);
        m_retire[track].swap(m_held[lp].track);
        m_retiring |= bit;
        m_heldValid[lp] = false;
        return true;
    }

    bool holdEveryTake(const LoopEngine& engine) {
        int budget = kSharesPerBlock;
        bool everyHeld = true;
        for (int lp = 0; lp < kLoopers; lp++) {
            const bool settled = engine.takeState(lp) == LoopEngine::TakeState::Settled;
            const uint32_t serial = engine.takeSerial(lp);
            if (settled ? (m_heldValid[lp] && m_held[lp].serial == serial) : !m_heldValid[lp]) continue;
            if (m_heldValid[lp] && !retireHeld(lp)) { everyHeld = false; continue; }
            if (!settled) continue;
            const int chunks = engine.chunksHeld(lp);
            if (chunks > budget && budget < kSharesPerBlock) {
                m_shareBudgetDeferrals.fetch_add(1, std::memory_order_relaxed);
                everyHeld = false;
                continue;
            }
            m_held[lp].serial = serial;
            if (!engine.shareTake(lp, m_held[lp])) { everyHeld = false; continue; }
            m_heldValid[lp] = true;
            budget -= chunks;
            m_sharesTaken.fetch_add((uint64_t)chunks, std::memory_order_relaxed);
        }
        return everyHeld;
    }

    void writeOutbox(const LoopEngine& engine, const Master& m) {
        uint8_t* const bytes = reinterpret_cast<uint8_t*>(m_outbox.data());
        uint32_t* const chunkWords = m_outbox.data() + kChunksOffset / sizeof(uint32_t);
        uint32_t entries = 0;
        uint32_t settledMask = 0;
        if (liveLoopBalance().version() != m_balanceVersion) liveLoopBalance().read(m_balance, m_balanceVersion);
        for (int lp = 0; lp < kLoopers; lp++) {
            PayloadLooper L;
            std::memset(&L, 0, sizeof L);
            const LoopRide& ride = m_balance.ride[(size_t)lp];
            L.rideAt = ride.at;
            L.rideVolume = ride.volume;
            L.rideTop = ride.top;
            L.rideJoined = ride.joined ? 1u : 0u;
            const LoopEngine::LooperControls c = engine.controlsOf(lp);
            L.play = c.play;
            L.volume = c.vol;
            L.sidechain = c.sidechainSrc;
            L.latencyBias = c.latencyBias;
            if (m_heldValid[lp]) {
                LoopEngine::StoredTake& held = m_held[lp];
                engine.describeTake(lp, m.phase, held);
                const int count = held.track.copyChunkMap(chunkWords + entries, (int)(kLargestChunkEntries - entries));
                if (count >= 0) {
                    L.settled = 1;
                    L.serial = held.serial;
                    L.tailEnd = held.tailEnd;
                    L.firstChunk = entries;
                    L.chunkCount = (uint32_t)count;
                    L.chunksHeld = (uint32_t)held.track.chunksHeld();
                    L.wlen = held.wlen;
                    L.rsm = held.rsm;
                    L.coff = held.coff;
                    L.rposAtTop = held.rposAtTop;
                    L.readPosition = engine.readPosition(lp);
                    L.s = held.s;
                    L.v = held.v;
                    L.latencyBias = held.latencyBias;
                    entries += (uint32_t)count;
                    settledMask |= 1u << lp;
                }
            }
            std::memcpy(bytes + kLoopersOffset + (size_t)lp * sizeof(PayloadLooper), &L, sizeof L);
        }
        PayloadHead h;
        std::memset(&h, 0, sizeof h);
        h.magic = kMagic;
        h.format = kFormat;
        h.loopers = (uint32_t)kLoopers;
        h.chunkSamples = (uint32_t)SamplePool::kChunkSamples;
        h.poolChunks = m_pool.totalChunks();
        h.sampleRate = (uint32_t)m_sampleRate;
        h.chunkEntries = entries;
        h.masterLooper = m.masterLooper < 0 || m.masterLooper >= kLoopers ? 0 : m.masterLooper;
        h.snapshot = ++m_snapshotIndex;
        h.audioSampleCount = m.audioSampleCount;
        h.masterPhase = m.phase;
        h.phaseSlope = m.phaseSlope;
        h.heardMicros = m.heardMicros;
        h.masterLen = m.masterLen;
        h.recordedBeats = m.recordedBeats;
        h.recordedBpm = m.recordedBpm;
        h.effSpeed = m.effSpeed;
        h.manualSpeed = m.manualSpeed;
        h.settledLoopers = settledMask;
        h.allLoopsVolume = m_balance.allLoops;
        std::memcpy(bytes, &h, sizeof h);
        m_outboxBytes = kChunksOffset + (size_t)entries * sizeof(uint32_t);
        m_outboxRelease = m_retiring;
        m_retiring = 0;
        m_outboxState.store(kOutboxFilled, std::memory_order_release);
    }

    void supersede() {
        std::vector<uint32_t> empty(kChunksOffset / sizeof(uint32_t), 0u);
        PayloadHead h;
        std::memset(&h, 0, sizeof h);
        h.magic = kMagic;
        h.format = kFormat;
        h.loopers = (uint32_t)kLoopers;
        h.chunkSamples = (uint32_t)SamplePool::kChunkSamples;
        h.poolChunks = m_pool.totalChunks();
        h.sampleRate = (uint32_t)m_sampleRate;
        h.manualSpeed = 1.0f;
        h.effSpeed = 1.0f;
        h.phaseSlope = 1.0;
        h.allLoopsVolume = LoopBalance::kUnknown;
        std::memcpy(empty.data(), &h, sizeof h);
        if (!m_pool.publishJournal(empty.data(), kChunksOffset))
            std::fprintf(stderr, "[journal] could not supersede the rejected journal\n");
    }

    void wake() {
        wakeEventFd(m_wakeFd);
    }

    void releaseRetired(uint64_t mask) {
        if (mask == 0) return;
        for (int t = 0; t < kRetireTracks; t++)
            if (mask >> t & 1ull) m_retire[t].clear();
        m_spare.fetch_or(mask, std::memory_order_release);
    }

    void publishOutbox() {
        int filled = kOutboxFilled;
        if (!m_outboxState.compare_exchange_strong(filled, kOutboxPublishing, std::memory_order_acq_rel, std::memory_order_acquire)) return;
        const uint64_t release = m_outboxRelease;
        if (publishPayload(m_outbox.data(), m_outboxBytes)) {
            m_published.fetch_add(1, std::memory_order_relaxed);
            releaseRetired(release | m_releaseAfterNextPublish);
            m_releaseAfterNextPublish = 0;
        } else {
            m_publishFailures.fetch_add(1, std::memory_order_relaxed);
            m_releaseAfterNextPublish |= release;
        }
        m_outboxState.store(kOutboxEmpty, std::memory_order_release);
    }

    void publishUntilStopped() {
        pthread_setname_np(pthread_self(), "loop-journal");
        for (;;) {
            uint64_t wakes = 0;
            const ssize_t got = read(m_wakeFd, &wakes, sizeof wakes);
            if (got < 0 && errno == EINTR) continue;
            publishOutbox();
            if (m_stopping.load(std::memory_order_acquire)) {
                publishOutbox();
                return;
            }
        }
    }

    SamplePool& m_pool;
    int m_sampleRate;
    Timing m_timing;
    bool m_enabled = false;

    Recovery m_recovery = Recovery::NotTried;
    const char* m_rejection = nullptr;
    uint64_t m_recoveredSequence = 0;
    Decoded m_restored;
    Controls m_restoredControls;
    LoopEngine::StoredTake m_restore[kLoopers];
    bool m_restorePending = false;

    LoopEngine::StoredTake m_held[kLoopers];
    bool m_heldValid[kLoopers] = {};
    PoolTrack m_retire[kRetireTracks];
    uint64_t m_retiring = 0;
    std::atomic<uint64_t> m_spare{0};

    LooperSign m_signed[kLoopers];
    Master m_signedMaster;
    LoopBalance m_balance;
    uint32_t m_balanceVersion = 0;
    bool m_dirty = true;
    int64_t m_framesSinceSnapshot = 0;
    uint64_t m_snapshotIndex = 0;

    std::vector<uint32_t> m_outbox;
    size_t m_outboxBytes = 0;
    uint64_t m_outboxRelease = 0;
    std::atomic<int> m_outboxState{kOutboxEmpty};
    uint64_t m_releaseAfterNextPublish = 0;

    std::thread m_thread;
    int m_wakeFd = -1;
    std::atomic<bool> m_stopping{false};

    std::atomic<uint64_t> m_snapshots{0};
    std::atomic<uint64_t> m_published{0};
    std::atomic<uint64_t> m_publishFailures{0};
    std::atomic<uint64_t> m_outboxBusy{0};
    std::atomic<uint64_t> m_shareBudgetDeferrals{0};
    std::atomic<uint64_t> m_spareTrackDeferrals{0};
    std::atomic<uint64_t> m_sharesTaken{0};
};

}

#endif
