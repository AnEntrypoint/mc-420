#ifndef ALOOP_SHOWN_STATE_H
#define ALOOP_SHOWN_STATE_H

#include "audio_thread.h"
#include "event_wake.h"

#include <algorithm>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdint>
#include <ctime>

#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace aloop {

class ShownState {
public:
    static constexpr float kPeakFallPerSecond = 1.5f;
    static constexpr double kMovedBeatUs = 2000.0;
    static constexpr double kReanchorUs = 1e6;
    static constexpr double kMovedBpm = 0.1;

    bool publish(const AudioThread::Telemetry& t, int sampleRate) {
        holdPeaks(t, sampleRate);
        const Discrete now = discreteOf(t);
        const bool moved = beatMoved(t);
        if (now == m_discrete && !moved) return false;
        m_discrete = now;
        wake();
        return true;
    }

    void wake() {
        m_generation.fetch_add(1, std::memory_order_seq_cst);
        if (m_waiters.load(std::memory_order_seq_cst) == 0) return;
        ALOOP_NEVER_WAITS_IN_KERNEL;
        syscall(SYS_futex, word(), FUTEX_WAKE_PRIVATE, INT_MAX, nullptr, nullptr, 0);
    }

    uint32_t generation() const { return m_generation.load(std::memory_order_seq_cst); }

    void waitUntil(uint32_t seen, double monotonicUs) {
        const int64_t ns = (int64_t)(monotonicUs * 1000.0);
        const timespec until{(time_t)(ns / 1000000000), (long)(ns % 1000000000)};
        m_waiters.fetch_add(1, std::memory_order_seq_cst);
        syscall(SYS_futex, word(), FUTEX_WAIT_BITSET_PRIVATE, seen, &until, nullptr, FUTEX_BITSET_MATCH_ANY);
        m_waiters.fetch_sub(1, std::memory_order_seq_cst);
    }

    float heldInPeak() const { return m_inPeak.load(std::memory_order_relaxed); }
    float heldOutPeak() const { return m_outPeak.load(std::memory_order_relaxed); }

private:
    struct Discrete {
        uint32_t recording = 0, playing = 0, filled = 0, flags = 0;
        int fxBank = 0, beats = 0, peers = 0, keyHarmony = 0, barsToTheDrop = 0;
        bool operator==(const Discrete& o) const {
            return recording == o.recording && playing == o.playing && filled == o.filled && flags == o.flags && fxBank == o.fxBank &&
                   beats == o.beats && peers == o.peers && keyHarmony == o.keyHarmony && barsToTheDrop == o.barsToTheDrop;
        }
    };

    static Discrete discreteOf(const AudioThread::Telemetry& t) {
        Discrete d;
        for (int i = 0; i < AudioThread::Telemetry::kLoopers; i++) {
            d.recording |= (uint32_t)t.looperRec[i] << i;
            d.playing |= (uint32_t)t.looperPlay[i] << i;
            d.filled |= (uint32_t)t.looperHasContent[i] << i;
        }
        const bool flags[] = {t.granulatorOn, t.synthEngaged, t.monitorMode, t.usbRecording, t.sustainGate < 0.5f,
                              t.quantAllBeats > 0.5f, t.inputRecordable[0] > 0.5f, t.inputRecordable[1] > 0.5f};
        for (unsigned i = 0; i < sizeof flags / sizeof flags[0]; i++) d.flags |= (uint32_t)flags[i] << i;
        d.fxBank = (int)(t.fxBank + 0.5f);
        d.beats = (int)(t.recordedBeats + 0.5f);
        d.peers = t.linkPeers;
        d.keyHarmony = (int)t.keyHarmony;
        d.barsToTheDrop = (int)t.barsToTheDrop;
        return d;
    }

    void holdPeaks(const AudioThread::Telemetry& t, int sampleRate) {
        const uint64_t samples = t.audioSampleCount - m_peakSample;
        const float fall = sampleRate > 0 ? std::min(1.0f, (float)samples * kPeakFallPerSecond / (float)sampleRate) : 1.0f;
        m_peakSample = t.audioSampleCount;
        m_inPeak.store(std::max(t.inPeak, m_inPeak.load(std::memory_order_relaxed) - fall), std::memory_order_relaxed);
        m_outPeak.store(std::max(t.outPeak, m_outPeak.load(std::memory_order_relaxed) - fall), std::memory_order_relaxed);
    }

    bool beatMoved(const AudioThread::Telemetry& t) {
        const bool tempoMoved = std::fabs(t.bpm - m_bpm) >= kMovedBpm;
        bool moved = tempoMoved;
        const double sinceUs = t.blockOutputUs - m_anchorUs;
        if (!tempoMoved && t.recordedBeats >= 1.0f && t.bpm > 1.0 && m_bpm > 1.0) {
            double off = (double)t.masterPhaseBeats - m_anchorBeat - sinceUs * m_bpm / 60e6;
            off -= std::nearbyint(off / (double)t.recordedBeats) * (double)t.recordedBeats;
            moved = std::fabs(off) * 60e6 > kMovedBeatUs * m_bpm;
        }
        if (moved || sinceUs >= kReanchorUs || sinceUs < 0.0) {
            m_bpm = t.bpm;
            m_anchorUs = t.blockOutputUs;
            m_anchorBeat = t.masterPhaseBeats;
        }
        return moved;
    }

    static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t) && std::atomic<uint32_t>::is_always_lock_free,
                  "the generation doubles as a futex word");
    uint32_t* word() { return reinterpret_cast<uint32_t*>(&m_generation); }

    std::atomic<uint32_t> m_generation{0};
    std::atomic<uint32_t> m_waiters{0};
    std::atomic<float> m_inPeak{0.0f}, m_outPeak{0.0f};
    Discrete m_discrete;
    uint64_t m_peakSample = 0;
    double m_bpm = 0.0, m_anchorUs = 0.0, m_anchorBeat = 0.0;
};

inline ShownState g_shownState;

}

#endif
