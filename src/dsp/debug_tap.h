#ifndef ALOOP_DEBUG_TAP_H
#define ALOOP_DEBUG_TAP_H

#include "sample_pool.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <string>
#include <thread>

namespace aloop {

class DebugTap {
public:
    static constexpr int kChannels = 4;
    static constexpr int kMaxMarks = 8192;
    enum Mark : int { kCaptureXrun, kPlaybackXrun, kLateSynth };

    void configure(SamplePool* pool, int frames) {
        if (frames <= 0) return;
        m_track.reserve(pool, frames * kChannels);
        m_frames = frames;
        m_armed.store(true, std::memory_order_release);
    }

    bool recording() const { return m_frames && !m_held; }

    void push(float master, float synth, float loop, float input) {
        if (!m_frames || m_held) return;
        const int base = (int)(m_written % (uint64_t)m_frames) * kChannels;
        m_complete &= m_track.write(base, master);
        m_complete &= m_track.write(base + 1, synth);
        m_complete &= m_track.write(base + 2, loop);
        m_complete &= m_track.write(base + 3, input);
        m_written++;
    }

    void mark(Mark kind) {
        if (!m_frames || m_held) return;
        m_marks[m_markCount % kMaxMarks] = { m_written, kind };
        m_markCount++;
    }

    void endBlock() {
        m_held = m_holdRequested.load(std::memory_order_acquire);
        m_holdSeen.store(m_held, std::memory_order_release);
    }

    bool dump(const char* path) {
        if (!m_armed.load(std::memory_order_acquire)) return false;
        m_holdRequested.store(true, std::memory_order_release);
        bool held = false;
        for (int wait = 0; wait < 200 && !held; wait++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            held = m_holdSeen.load(std::memory_order_acquire);
        }
        const bool ok = held && writeFiles(path);
        m_holdRequested.store(false, std::memory_order_release);
        return ok;
    }

private:
    struct Entry { uint64_t frame; Mark kind; };

    bool writeFiles(const char* path) const {
        const uint64_t count = m_written < (uint64_t)m_frames ? m_written : (uint64_t)m_frames;
        const uint64_t first = m_written - count;
        FILE* audio = fopen((std::string(path) + ".s32").c_str(), "wb");
        if (!audio) return false;
        for (uint64_t f = first; f < m_written; f++) {
            const int base = (int)(f % (uint64_t)m_frames) * kChannels;
            int32_t frame[kChannels];
            for (int c = 0; c < kChannels; c++) {
                const double v = (double)m_track.read(base + c) * 2147483648.0;
                frame[c] = (int32_t)(v > 2147483647.0 ? 2147483647.0 : (v < -2147483648.0 ? -2147483648.0 : v));
            }
            fwrite(frame, sizeof frame, 1, audio);
        }
        const bool audioOk = fclose(audio) == 0;
        FILE* marks = fopen((std::string(path) + ".marks").c_str(), "w");
        if (!marks) return false;
        fprintf(marks, "frames %llu first %llu complete %d channels master,synth,loop,input\n",
                (unsigned long long)count, (unsigned long long)first, m_complete ? 1 : 0);
        static const char* const names[] = { "capture_xrun", "playback_xrun", "late_synth" };
        const int stored = m_markCount < kMaxMarks ? m_markCount : kMaxMarks;
        for (int i = 0; i < stored; i++)
            if (m_marks[i].frame >= first)
                fprintf(marks, "%s %llu\n", names[m_marks[i].kind], (unsigned long long)(m_marks[i].frame - first));
        return fclose(marks) == 0 && audioOk;
    }

    PoolTrack m_track;
    int m_frames = 0;
    uint64_t m_written = 0;
    bool m_held = false;
    bool m_complete = true;
    Entry m_marks[kMaxMarks] = {};
    int m_markCount = 0;
    std::atomic<bool> m_armed{false};
    std::atomic<bool> m_holdRequested{false};
    std::atomic<bool> m_holdSeen{false};
};

}

#endif
