#ifndef ALOOP_LOOPER_DESK_H
#define ALOOP_LOOPER_DESK_H

#include "loop_engine.h"
#include "sample_pool.h"
#include "flight_heard.h"
#include "../control/looper_commands.h"

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <iterator>

namespace aloop {

class LooperDesk {
public:
    static constexpr int kLoopers = LoopEngine::kLoopers;
    static constexpr int kFinishBlocks = 1;
    static constexpr int kDeferredCapacity = 256;
    enum class KeptBy : uint8_t { Nothing, Erase, Throw, ClearAll };

    struct Zones {
        float* rec = nullptr;
        float* finishReq = nullptr;
        float* finishTarget = nullptr;
        float* erase = nullptr;
    };

    static constexpr uint32_t kReserveShareOfPool = 8;

    LooperDesk(SamplePool* pool, int sampleRate, KeptLoops& published = keptLoops())
        : m_pool(pool), m_wipeLimitSamples(sampleRate), m_published(published) {
        for (Kept& k : m_kept) k.take.track.reserve(pool, LoopEngine::kMaxLen);
        std::fill(std::begin(m_wipeSamples), std::end(m_wipeSamples), (int64_t)-1);
    }

    void bind(int looper, const Zones& zones) { m_zones[looper] = zones; }

    void beginBlock(LoopEngine& engine, int frames, LooperCommandQueue& queue = looperCommands()) {
        beginBlock(engine, frames, queue, [](int64_t) { return false; });
    }

    template <class PressedAfterBlock>
    void beginBlock(LoopEngine& engine, int frames, LooperCommandQueue& queue, PressedAfterBlock pressedAfterBlock) {
        bool touched[kLoopers] = {};
        bool everyTouched = false;
        const auto waits = [&](const LooperCommand& c) {
            if (collides(c, touched, everyTouched)) return true;
            if (c.kind == LooperCommand::Kind::Arm && m_clearingSamples >= 0) return everyTouched = true;
            if (c.kind == LooperCommand::Kind::Erase && c.looper >= 0 && c.looper < kLoopers && engine.writesItsTail(c.looper) && m_wipeSamples[c.looper] < 0) {
                touched[c.looper] = true;
                return true;
            }
            if (c.kind != LooperCommand::Kind::Arm || c.pressMicros == 0 || c.looper < 0 || c.looper >= kLoopers) return false;
            if (!pressedAfterBlock(c.pressMicros)) return false;
            touched[c.looper] = true;
            m_armsHeldBack++;
            return true;
        };
        int stillDeferred = 0;
        for (int i = 0; i < m_deferredCount; i++) {
            const LooperCommand c = m_deferred[i];
            if (waits(c)) m_deferred[stillDeferred++] = c;
            else apply(c, engine, touched, everyTouched);
        }
        m_deferredCount = stillDeferred;
        LooperCommand c;
        while (m_deferredCount < kDeferredCapacity && queue.pop(c)) {
            if (m_deferredCount > 0 || waits(c)) m_deferred[m_deferredCount++] = c;
            else apply(c, engine, touched, everyTouched);
        }
        releaseKeptBelowReserve();
        writeZones(engine, frames);
        publishKept();
    }

    void adoptRestores(LoopEngine& engine, double masterPhase) {
        if (!m_restoreOwed) return;
        m_restoreOwed = false;
        bool firstLoopReturns = false;
        for (int lp = 0; lp < kLoopers; lp++) {
            Kept& k = m_kept[lp];
            if (!k.restoreOwed) continue;
            k.restoreOwed = false;
            if (engine.takeState(lp) == LoopEngine::TakeState::Recording || holdsAnotherTake(engine, lp, k.take.serial)) { drop(k); continue; }
            firstLoopReturns = firstLoopReturns || engine.firstLoopWasAway(k.take);
            engine.catchUpWithTheGrid(lp, masterPhase, k.take);
            engine.followPunch(k.take);
            k.take.rposAtTop += masterPhase * k.take.s * k.take.v;
            engine.adoptTake(lp, k.take);
            k.take.track.clear();
            k.by = KeptBy::Nothing;
        }
        if (firstLoopReturns) engine.resumeMasterPhase(masterPhase);
        publishKept();
    }

    void noteMasterPhase(double masterPhase) { m_lastMasterPhase = masterPhase; }
    uint64_t armsHeldBack() const { return m_armsHeldBack; }
    float clearAll() const { return m_clearingSamples >= 0 ? 1.0f : 0.0f; }
    int64_t armPressMicros(int looper) const { return m_armPressMicros[looper]; }
    int64_t takeArmPressMicros(int looper) {
        const int64_t micros = m_armPressMicros[looper];
        m_armPressMicros[looper] = 0;
        return micros;
    }

private:
    struct Kept {
        LoopEngine::StoredTake take;
        KeptBy by = KeptBy::Nothing;
        bool restoreOwed = false;
    };

    static bool collides(const LooperCommand& c, const bool* touched, bool everyTouched) {
        if (everyTouched) return true;
        if (c.looper == LooperCommand::kEveryLooper) {
            if (c.kind != LooperCommand::Kind::ClearAll) return false;
            for (int lp = 0; lp < kLoopers; lp++) if (touched[lp]) return true;
            return false;
        }
        return c.looper >= 0 && c.looper < kLoopers && touched[c.looper];
    }

    void apply(const LooperCommand& c, LoopEngine& engine, bool* touched, bool& everyTouched) {
        const bool every = c.looper == LooperCommand::kEveryLooper;
        if (!every && (c.looper < 0 || c.looper >= kLoopers)) return;
        const int lp = c.looper;
        heardInFlight().note(commandRecord(flightFrame().load(std::memory_order_relaxed), FlightKind::CommandTaken, (int)c.kind, c.looper, c.target));
        switch (c.kind) {
        case LooperCommand::Kind::Arm:
            drop(m_kept[lp]);
            m_rec[lp] = true;
            m_finishTarget[lp] = 0.0f;
            m_wipeSamples[lp] = -1;
            m_armPressMicros[lp] = c.pressMicros;
            touched[lp] = true;
            break;
        case LooperCommand::Kind::Finish:
            m_rec[lp] = false;
            m_finishBlocks[lp] = kFinishBlocks;
            m_finishTarget[lp] = std::min(c.target, (float)LoopEngine::kLongestLoop);
            touched[lp] = true;
            break;
        case LooperCommand::Kind::Erase:
            if (engine.takeState(lp) == LoopEngine::TakeState::Settled) keepOnly(engine, lp, c.target > 0.0f ? KeptBy::Throw : KeptBy::Erase);
            else if (c.target > 0.0f) keepRunning(engine, lp, c.target);
            m_rec[lp] = false;
            m_finishBlocks[lp] = 0;
            m_finishTarget[lp] = 0.0f;
            m_wipeSamples[lp] = 0;
            touched[lp] = true;
            break;
        case LooperCommand::Kind::ClearAll:
            for (int k = 0; k < kLoopers; k++) {
                drop(m_kept[k]);
                keep(engine, k, KeptBy::ClearAll);
                m_rec[k] = false;
                m_finishBlocks[k] = 0;
                m_finishTarget[k] = 0.0f;
                m_wipeSamples[k] = -1;
                touched[k] = true;
            }
            m_clearingSamples = 0;
            everyTouched = true;
            break;
        case LooperCommand::Kind::Restore:
            for (int k = 0; k < kLoopers; k++) {
                Kept& kept = m_kept[k];
                if (kept.by == KeptBy::Nothing) continue;
                if (every ? kept.by != KeptBy::ClearAll : k != lp) continue;
                kept.restoreOwed = true;
                m_restoreOwed = true;
                m_wipeSamples[k] = -1;
                touched[k] = true;
            }
            if (every && m_restoreOwed) m_clearingSamples = -1;
            break;
        case LooperCommand::Kind::Forget:
            for (int k = 0; k < kLoopers; k++) if (every || k == lp) drop(m_kept[k]);
            break;
        }
    }

    void keep(const LoopEngine& engine, int lp, KeptBy by) {
        Kept& k = m_kept[lp];
        if (engine.takeState(lp) != LoopEngine::TakeState::Settled) return;
        engine.describeTake(lp, m_lastMasterPhase, k.take);
        if (!engine.shareTake(lp, k.take)) { drop(k); return; }
        k.by = by;
        k.restoreOwed = false;
    }

    void dropAll(KeptBy by) {
        for (Kept& k : m_kept) if (k.by == by) drop(k);
    }

    void keepOnly(const LoopEngine& engine, int lp, KeptBy by) {
        dropAll(by);
        keep(engine, lp, by);
    }

    void keepRunning(const LoopEngine& engine, int lp, float length) {
        Kept& k = m_kept[lp];
        if (!engine.describeRunningTake(lp, std::min(length, (float)LoopEngine::kLongestLoop), m_lastMasterPhase, k.take)) return;
        dropAll(KeptBy::Throw);
        k.take.track.shareFrom(engine.trackOf(lp));
        k.take.silent = k.take.track.empty();
        k.by = KeptBy::Throw;
        k.restoreOwed = false;
    }

    static bool takeRunning(const LoopEngine& engine, int lp) {
        const LoopEngine::TakeState state = engine.takeState(lp);
        return state == LoopEngine::TakeState::Recording || state == LoopEngine::TakeState::Settling;
    }

    static bool holdsAnotherTake(const LoopEngine& engine, int lp, uint32_t keptSerial) {
        if (!engine.holdsTake(lp)) return false;
        LoopEngine::StoredTake now;
        engine.describeTake(lp, 0.0, now);
        return now.serial != keptSerial;
    }

    static void drop(Kept& k) {
        k.take.track.clear();
        k.by = KeptBy::Nothing;
        k.restoreOwed = false;
    }

    void releaseKeptBelowReserve() {
        if (!m_pool || m_pool->freeChunks() >= m_pool->totalChunks() / kReserveShareOfPool) return;
        for (Kept& k : m_kept) if (!k.restoreOwed) drop(k);
    }

    void writeZones(LoopEngine& engine, int frames) {
        for (int lp = 0; lp < kLoopers; lp++) {
            const Zones& z = m_zones[lp];
            if (z.rec && m_rec[lp]) *z.rec = 1.0f;
            if (m_finishBlocks[lp] > 0) {
                m_finishBlocks[lp]--;
                if (z.finishReq) *z.finishReq = 1.0f;
            } else if (!takeRunning(engine, lp)) {
                m_finishTarget[lp] = 0.0f;
            }
            if (z.finishTarget) *z.finishTarget = m_finishTarget[lp];
            if (m_wipeSamples[lp] >= 0) {
                if (z.erase) *z.erase = 1.0f;
                if (wiped(engine, lp, m_wipeSamples[lp])) m_wipeSamples[lp] = -1;
                else m_wipeSamples[lp] += frames;
            }
        }
        if (m_clearingSamples >= 0) {
            bool all = true;
            for (int lp = 0; lp < kLoopers && all; lp++) all = wiped(engine, lp, m_clearingSamples);
            if (all) m_clearingSamples = -1;
            else m_clearingSamples += frames;
        }
    }

    bool wiped(const LoopEngine& engine, int lp, int64_t wipingFor) const {
        if (wipingFor >= m_wipeLimitSamples) return true;
        return wipingFor > 0 && engine.chunksHeld(lp) == 0 && engine.takeState(lp) == LoopEngine::TakeState::Empty;
    }

    void publishKept() {
        uint32_t erased = 0, cleared = 0;
        for (int lp = 0; lp < kLoopers; lp++) {
            if (m_kept[lp].by == KeptBy::Erase || m_kept[lp].by == KeptBy::Throw) erased |= 1u << lp;
            if (m_kept[lp].by == KeptBy::ClearAll) cleared |= 1u << lp;
        }
        m_published.erased.store(erased, std::memory_order_release);
        m_published.cleared.store(cleared, std::memory_order_release);
    }

    SamplePool* m_pool;
    int64_t m_wipeLimitSamples;
    Zones m_zones[kLoopers];
    Kept m_kept[kLoopers];
    bool m_rec[kLoopers] = {};
    int m_finishBlocks[kLoopers] = {};
    float m_finishTarget[kLoopers] = {};
    int64_t m_wipeSamples[kLoopers] = {};
    int64_t m_armPressMicros[kLoopers] = {};
    int64_t m_clearingSamples = -1;
    bool m_restoreOwed = false;
    double m_lastMasterPhase = 0.0;
    LooperCommand m_deferred[kDeferredCapacity];
    int m_deferredCount = 0;
    uint64_t m_armsHeldBack = 0;
    KeptLoops& m_published;
};

}

#endif
