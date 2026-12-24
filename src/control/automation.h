#ifndef ALOOP_AUTOMATION_H
#define ALOOP_AUTOMATION_H

#include "press_times.h"
#include "loop_moves.h"
#include "volume_effects.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aloop {

class Automation {
public:
    using Moves = LoopMoves<kVolumeEffectHosts, kVolumeEffects, kVolumeEffectLoops>;
    using Amounts = std::array<float, (size_t)kVolumeEffects>;
    static constexpr unsigned kTapMs = pressTime(600);

    struct LoopKept {
        Moves::HostLanes lanes;
        std::vector<Moves::Loose> followers;
    };
    struct Kept {
        Moves::AllLanes lanes;
        bool live = false;
    };

    void press(unsigned nowMs, bool canBeATap) {
        m_down = true;
        m_canBeATap = canBeATap;
        m_sinceMs = nowMs;
        if (m_meantBefore) m_canBeATap = false;
        m_held |= m_meantBefore;
    }
    void release(unsigned nowMs) {
        const bool tapped = m_down && m_canBeATap && nowMs - m_sinceMs < kTapMs;
        m_down = false;
        if (tapped) switchLive(!m_live);
    }
    void switchLive(bool on) {
        m_live = on && volumeEffects().areHeard();
        volumeEffects().switchLive(m_live);
    }
    void hold(int host) {
        m_held |= 1u << host;
        m_canBeATap = false;
    }
    void mean(int host) {
        m_meantBefore |= 1u << host;
        if (m_down) hold(host);
    }
    bool letGo(int host) {
        const uint32_t before = m_held;
        m_meantBefore &= ~(1u << host);
        m_held &= ~(1u << host);
        return m_held != before;
    }
    void abandon() {
        m_down = false;
        m_held = 0;
        m_meantBefore = 0;
    }

    bool isDown() const { return m_down; }
    bool isHeld() const { return m_down || m_held != 0; }
    bool liveIsOn() const { return m_live; }
    uint32_t targets() const { return m_held ? m_held : m_down || m_live ? 1u << kLiveEffectsHost : 0u; }
    int shown() const {
        for (int host = 0; host < kVolumeEffectHosts; host++) if (targets() >> host & 1u) return host;
        return -1;
    }

    template <class Turned>
    void turn(int effect, const Turned& turned, uint32_t hostsThatSound, bool flat, int newestLoop, int64_t atMicros) {
        if (effect < 0 || effect >= kVolumeEffects || !volumeEffects().areHeard()) return;
        m_canBeATap = false;
        const uint32_t hosts = targets() & (hostsThatSound | ~kEveryLoop);
        int first = 0;
        while (first < kVolumeEffectHosts && !(hosts >> first & 1u)) first++;
        if (first == kVolumeEffectHosts) return;
        const float now = std::clamp((float)turned(m_moves.value(first, effect)), 0.0f, 1.0f);
        for (int host = first; host < kVolumeEffectHosts; host++) {
            if (!(hosts >> host & 1u)) continue;
            const bool isLoop = host < kVolumeEffectLoops;
            if (isLoop && m_takes[(size_t)host].runs) {
                m_takes[(size_t)host].own |= 1u << effect;
                m_moves.stand(host, effect, now);
            } else if (flat) m_moves.flat(host, effect, now, atMicros);
            else m_moves.turned(host, effect, now, isLoop ? host : newestLoop, atMicros);
            volumeEffects().set(host, effect, now);
            if (!isLoop && !m_live) switchLive(true);
        }
    }

    float value(int effect) const { return shown() < 0 ? 0.0f : m_moves.value(shown(), effect); }
    bool repeats(int effect) const { return shown() >= 0 && m_moves.repeats(shown(), effect); }
    float moveAt(int effect, float place01) const { return shown() < 0 ? 0.0f : m_moves.at(shown(), effect, place01); }

    void loopStandsAt(int loop, double place, double beats, int64_t atMicros) { m_moves.loopStandsAt(loop, place, beats, atMicros); }
    void loopIsGone(int loop) { m_moves.loopIsGone(loop); }
    void follow(int64_t nowMicros) {
        m_moves.follow(nowMicros, [](int host, int effect, float now) { volumeEffects().set(host, effect, now); });
    }

    void startsClean(int loop) {
        takeLoop(loop);
        tellHost(loop);
    }
    void takeRunsAt(int loop, double sample) {
        Take& take = m_takes[(size_t)loop];
        take.runs = true;
        Amounts now;
        for (int effect = 0; effect < kVolumeEffects; effect++) {
            const float live = m_live ? m_moves.value(kLiveEffectsHost, effect) : 0.0f;
            if (!(take.own >> effect & 1u)) m_moves.stand(loop, effect, live);
            now[(size_t)effect] = m_moves.value(loop, effect);
        }
        tellHost(loop);
        if (take.points.empty() || take.points.back().amounts != now) take.points.push_back({ sample, now });
    }
    void takeEnds(int loop, double samples, double beats) {
        const Take take = std::exchange(m_takes[(size_t)loop], Take{});
        if (take.points.empty() || samples <= 0.0) return;
        const int count = std::clamp((int)std::lround(beats * Moves::kCellsPerBeat), Moves::kFewestCells, Moves::kMostCells);
        for (int effect = 0; effect < kVolumeEffects; effect++) {
            std::vector<float> cells((size_t)count);
            size_t point = 0;
            for (int c = 0; c < count; c++) {
                const double sample = samples * (double)c / (double)count;
                while (point + 1 < take.points.size() && take.points[point + 1].sample <= sample) point++;
                cells[(size_t)c] = take.points[point].amounts[(size_t)effect];
            }
            m_moves.bring(loop, effect, loop, std::move(cells));
        }
        tellHost(loop);
    }

    LoopKept takeLoop(int loop) {
        m_takes[(size_t)loop] = Take{};
        LoopKept kept;
        kept.lanes = m_moves.takeHost(loop);
        kept.followers = m_moves.letGoOfClock(loop);
        m_moves.forgetUndoOf(loop);
        m_moves.loopIsGone(loop);
        return kept;
    }
    void bring(int loop, int effect, const Moves::Lane& lane) {
        m_moves.bringLane(loop, effect, lane, loop);
        tellHost(loop);
    }
    void giveLoop(int loop, const LoopKept& kept) {
        m_moves.giveHost(loop, kept.lanes);
        m_moves.takeUp(kept.followers);
        tellHost(loop);
    }

    Kept takeEverything() {
        Kept kept{ m_moves.takeAll(), m_live };
        for (Take& take : m_takes) take = Take{};
        for (int loop = 0; loop < kVolumeEffectLoops; loop++) m_moves.loopIsGone(loop);
        m_live = false;
        return kept;
    }
    void giveEverything(const Kept& kept) {
        m_moves.giveAll(kept.lanes);
        switchLive(kept.live);
        tellEveryHost();
    }
    void tellHost(int host) const {
        for (int effect = 0; effect < kVolumeEffects; effect++) volumeEffects().set(host, effect, m_moves.value(host, effect));
    }
    void tellEveryHost() const {
        volumeEffects().switchLive(m_live);
        for (int host = 0; host < kVolumeEffectHosts; host++) tellHost(host);
    }
    bool rests() const { return !m_live && m_moves.allRest(); }

    const Moves& moves() const { return m_moves; }

    bool takeUndoable() { return m_moves.takeUndoable(); }
    bool canUndo() const { return m_moves.canUndo(); }
    void undo() {
        m_moves.undo([](int, int, float) {});
        tellEveryHost();
    }

private:
    static constexpr uint32_t kEveryLoop = (1u << kVolumeEffectLoops) - 1u;
    struct Point { double sample; Amounts amounts; };
    struct Take {
        bool runs = false;
        uint32_t own = 0;
        std::vector<Point> points;
    };

    Moves m_moves;
    std::array<Take, (size_t)kVolumeEffectLoops> m_takes;
    bool m_down = false;
    bool m_canBeATap = false;
    bool m_live = false;
    unsigned m_sinceMs = 0;
    uint32_t m_held = 0;
    uint32_t m_meantBefore = 0;
};

}

#endif
