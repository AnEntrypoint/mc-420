#ifndef ALOOP_PERFORMANCE_AUDIO_H
#define ALOOP_PERFORMANCE_AUDIO_H

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <fcntl.h>
#include <unistd.h>

#include "../dsp/loop_engine.h"
#include "../dsp/sampler/sampler.h"

namespace aloop {

class SaveProgress {
public:
    void start(uint64_t bytes) {
        m_written.store(0, std::memory_order_relaxed);
        m_total.store(bytes, std::memory_order_relaxed);
    }
    void add(uint64_t bytes) { m_written.fetch_add(bytes, std::memory_order_relaxed); }
    int permille() const {
        const uint64_t total = m_total.load(std::memory_order_relaxed);
        if (total == 0) return 0;
        return (int)std::min<uint64_t>(1000, m_written.load(std::memory_order_relaxed) * 1000 / total);
    }

private:
    std::atomic<uint64_t> m_total{0};
    std::atomic<uint64_t> m_written{0};
};

constexpr uint32_t kWavHeaderBytes = 44;
constexpr auto kPauseBetweenWrites = std::chrono::microseconds(500);

class WavWriter {
public:
    WavWriter(const std::string& path, int sampleRate, bool floats, uint32_t frames, SaveProgress* progress)
        : m_progress(progress), m_floats(floats), m_frames(frames) {
        m_fd = open(path.c_str(), O_CREAT | O_WRONLY | O_TRUNC | O_CLOEXEC, 0644);
        m_ok = m_fd >= 0;
        const uint32_t width = floats ? 4u : 2u;
        const uint32_t dataBytes = frames * width;
        uint8_t* at = m_buffer;
        auto tag = [&](const char* t) { std::memcpy(at, t, 4); at += 4; };
        auto le = [&](uint32_t v, int bytes) { for (int i = 0; i < bytes; i++) *at++ = (uint8_t)(v >> (8 * i)); };
        tag("RIFF"); le(36 + dataBytes, 4); tag("WAVE");
        tag("fmt "); le(16, 4); le(floats ? 3 : 1, 2); le(1, 2);
        le((uint32_t)sampleRate, 4); le((uint32_t)sampleRate * width, 4); le(width, 2); le(width * 8, 2);
        tag("data"); le(dataBytes, 4);
        m_filled = (size_t)(at - m_buffer);
    }
    WavWriter(const WavWriter&) = delete;
    WavWriter& operator=(const WavWriter&) = delete;
    ~WavWriter() { if (m_fd >= 0) close(m_fd); }

    void put(float v) {
        if (m_filled + 4 > sizeof m_buffer) flush();
        if (m_floats) {
            std::memcpy(m_buffer + m_filled, &v, 4);
            m_filled += 4;
        } else {
            const long whole = std::lround(std::clamp(v, -32768.0f, 32767.0f));
            m_buffer[m_filled++] = (uint8_t)whole;
            m_buffer[m_filled++] = (uint8_t)(whole >> 8);
        }
        m_put++;
    }

    bool finish() {
        flush();
        if (m_ok && fsync(m_fd) != 0) m_ok = false;
        if (m_fd >= 0 && close(m_fd) != 0) m_ok = false;
        m_fd = -1;
        return m_ok && m_put == m_frames;
    }

private:
    void flush() {
        size_t done = 0;
        while (m_ok && done < m_filled) {
            const ssize_t w = write(m_fd, m_buffer + done, m_filled - done);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) m_ok = false;
            else done += (size_t)w;
        }
        if (m_progress) m_progress->add(m_filled);
        m_filled = 0;
        std::this_thread::sleep_for(kPauseBetweenWrites);
    }

    SaveProgress* m_progress;
    int m_fd = -1;
    bool m_ok = false;
    bool m_floats;
    uint32_t m_frames;
    uint32_t m_put = 0;
    size_t m_filled = 0;
    uint8_t m_buffer[16384];
};

inline float cubicBetween(float fr, const float* t) {
    return t[1] + 0.5f * fr * ((t[2] - t[0])
                             + fr * ((2.0f * t[0] - 5.0f * t[1] + 4.0f * t[2] - t[3])
                                   + fr * (3.0f * (t[1] - t[2]) + t[3] - t[0])));
}

class TakeRenderer {
public:
    explicit TakeRenderer(const LoopEngine::StoredTake& take)
        : m_take(take), m_length((int)take.wlen), m_rate(take.s * take.v),
          m_tailReady(take.tailEnd >= m_length + LoopEngine::kSeam + 3) {}

    double rate() const { return m_rate; }
    bool playsAsRecorded() const { return m_rate == 1.0; }
    uint32_t frames() const { return (uint32_t)std::max(1L, std::lround((double)m_length / m_rate)); }

    float at(uint32_t frame) const {
        const double pos = std::fmod((double)frame * m_rate, (double)m_length);
        const int base = (int)pos;
        const float fr = (float)(pos - (double)base);
        float tap[4];
        for (int k = 0; k < 4; k++) tap[k] = inLoop(base - 1 + k);
        const float here = cubicBetween(fr, tap);
        if (!m_tailReady || pos >= (double)LoopEngine::kSeam) return here;
        for (int k = 0; k < 4; k++) tap[k] = m_take.track.read(m_length + base - 1 + k);
        const float continuation = cubicBetween(fr, tap);
        return continuation + (float)(pos / (double)LoopEngine::kSeam) * (here - continuation);
    }

private:
    float inLoop(int i) const {
        if (i < 0) return m_take.track.read(i + m_length);
        if (i >= m_length && !m_tailReady) return m_take.track.read(i % m_length);
        return m_take.track.read(i);
    }

    const LoopEngine::StoredTake& m_take;
    int m_length;
    double m_rate;
    bool m_tailReady;
};

inline uint32_t storedFrames(const LoopEngine::StoredTake& take) {
    return (uint32_t)std::max((int)take.wlen, take.tailEnd + 1);
}

class WavReader {
public:
    explicit WavReader(const std::string& path) : m_file(fopen(path.c_str(), "rb")) { m_ok = m_file && header(); }
    WavReader(const WavReader&) = delete;
    WavReader& operator=(const WavReader&) = delete;
    ~WavReader() { if (m_file) fclose(m_file); }

    bool ok() const { return m_ok; }
    bool floats() const { return m_format == 3 && m_bits == 32; }
    bool integers() const { return m_format == 1 && m_bits == 16; }
    int sampleRate() const { return (int)m_rate; }
    uint32_t frames() const { return m_dataBytes / (m_bits / 8u); }

    bool readInto(PoolTrack& track, float gain) {
        uint8_t raw[4096];
        float samples[sizeof raw / 2];
        const uint32_t width = m_bits / 8u, total = frames();
        for (uint32_t done = 0; done < total;) {
            const uint32_t run = std::min<uint32_t>(total - done, (uint32_t)sizeof raw / width);
            if (fread(raw, width, run, m_file) != run) return false;
            for (uint32_t i = 0; i < run; i++) {
                if (floats()) {
                    std::memcpy(&samples[i], raw + i * 4u, 4);
                    if (!std::isfinite(samples[i])) return false;
                    samples[i] *= gain;
                } else {
                    const float v = (float)(int16_t)(raw[i * 2u] | raw[i * 2u + 1u] << 8);
                    samples[i] = gain == 1.0f ? v : std::clamp(std::round(v * gain), -32768.0f, 32767.0f);
                }
            }
            if (track.writeRange((int)done, samples, (int)run) != 0) return false;
            done += run;
        }
        return true;
    }

private:
    uint32_t little(const uint8_t* p, int bytes) const {
        uint32_t v = 0;
        for (int i = 0; i < bytes; i++) v |= (uint32_t)p[i] << (8 * i);
        return v;
    }

    bool header() {
        uint8_t h[16];
        if (fread(h, 1, 12, m_file) != 12 || std::memcmp(h, "RIFF", 4) != 0 || std::memcmp(h + 8, "WAVE", 4) != 0) return false;
        while (fread(h, 1, 8, m_file) == 8) {
            const uint32_t size = little(h + 4, 4);
            if (std::memcmp(h, "data", 4) == 0) {
                m_dataBytes = size;
                return (floats() || integers()) && m_channels == 1;
            }
            uint32_t skip = size + (size & 1u);
            if (std::memcmp(h, "fmt ", 4) == 0) {
                if (size < 16 || fread(h, 1, 16, m_file) != 16) return false;
                m_format = little(h, 2);
                m_channels = little(h + 2, 2);
                m_rate = little(h + 4, 4);
                m_bits = little(h + 14, 2);
                skip -= 16;
            }
            if (fseek(m_file, (long)skip, SEEK_CUR) != 0) return false;
        }
        return false;
    }

    FILE* m_file;
    bool m_ok = false;
    uint32_t m_format = 0, m_channels = 0, m_rate = 0, m_bits = 16, m_dataBytes = 0;
};

inline bool readClip(const std::string& path, int sampleRate, float gain, Sampler::Clip& out) {
    out.clear();
    WavReader in(path);
    if (!in.ok() || !in.integers() || in.sampleRate() != sampleRate) return false;
    if (in.frames() < 1 || in.frames() > (uint32_t)out.track.maxSamples()) return false;
    if (!in.readInto(out.track, gain)) {
        out.clear();
        return false;
    }
    out.len = (int)in.frames();
    out.loaded = true;
    return true;
}

inline uint64_t clipFileBytes(const Sampler::Clip& clip) {
    return clip.loaded ? kWavHeaderBytes + 2ull * (uint64_t)clip.len : 0;
}

inline bool writeClip(const std::string& path, const Sampler::Clip& clip, int sampleRate, SaveProgress& progress) {
    WavWriter out(path, sampleRate, false, (uint32_t)clip.len, &progress);
    for (int i = 0; i < clip.len; i++) out.put(clip.track.read(clip.origin + i));
    return out.finish();
}

}

#endif
