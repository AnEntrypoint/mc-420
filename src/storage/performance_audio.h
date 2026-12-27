#ifndef ALOOP_PERFORMANCE_AUDIO_H
#define ALOOP_PERFORMANCE_AUDIO_H

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <numeric>
#include <string>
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
constexpr float kLoudestStoredSample = 64.0f;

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

    void putRun(const float* run, uint32_t n) {
        if (!m_floats) {
            for (uint32_t i = 0; i < n; i++) put(run[i]);
            return;
        }
        while (n > 0) {
            if (m_filled + 4 > sizeof m_buffer) flush();
            const uint32_t room = (uint32_t)((sizeof m_buffer - m_filled) / 4);
            const uint32_t take = std::min(room, n);
            std::memcpy(m_buffer + m_filled, run, (size_t)take * 4);
            m_filled += (size_t)take * 4;
            m_put += take;
            run += take;
            n -= take;
        }
    }

    void putRun(const int16_t* run, uint32_t n) {
        if (m_floats) {
            for (uint32_t i = 0; i < n; i++) put((float)run[i]);
            return;
        }
        for (uint32_t i = 0; i < n; i++) {
            if (m_filled + 2 > sizeof m_buffer) flush();
            const uint16_t bits = (uint16_t)run[i];
            m_buffer[m_filled++] = (uint8_t)bits;
            m_buffer[m_filled++] = (uint8_t)(bits >> 8);
        }
        m_put += n;
    }

    bool finish() {
        flush();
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
    uint32_t storedFromFrame() const {
        if (!playsAsRecorded()) return frames();
        return m_tailReady ? (uint32_t)std::min(m_length, (int)LoopEngine::kSeam) : 0u;
    }

    template <typename Out>
    void render(Out& out) const {
        const uint32_t total = frames(), stored = storedFromFrame();
        for (uint32_t i = 0; i < stored; i++) out.put(at(i));
        float run[1024];
        for (uint32_t i = stored; i < total;) {
            const uint32_t n = std::min<uint32_t>(total - i, (uint32_t)(sizeof run / sizeof run[0]));
            m_take.track.copyRange((int)i, (int)n, run);
            out.putRun(run, n);
            i += n;
        }
    }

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
        return readEach(gain, [&](uint32_t at, const float* run, uint32_t n) { return track.writeRange((int)at, run, (int)n) == 0; });
    }

    bool readInto(ClipTrack& track, float gain) {
        if (!integers()) return false;
        return readEach(gain, [&](uint32_t at, const float* run, uint32_t n) {
            int16_t whole[kReadBytes / sizeof(int16_t)];
            for (uint32_t i = 0; i < n; i++) whole[i] = (int16_t)run[i];
            return track.writeRange((int)at, whole, (int)n) == 0;
        });
    }

    bool readInto(std::vector<float>& samples) {
        samples.resize(frames());
        return readEach(1.0f, [&](uint32_t at, const float* run, uint32_t n) { std::copy_n(run, n, samples.data() + at); return true; });
    }

private:
    static constexpr size_t kReadBytes = 4096;

    template <typename Keep>
    bool readEach(float gain, Keep keep) {
        uint8_t raw[kReadBytes];
        float samples[sizeof raw / 2];
        const uint32_t width = m_bits / 8u, total = frames();
        for (uint32_t done = 0; done < total;) {
            const uint32_t run = std::min<uint32_t>(total - done, (uint32_t)sizeof raw / width);
            if (fread(raw, width, run, m_file) != run) return false;
            for (uint32_t i = 0; i < run; i++) {
                if (floats()) {
                    std::memcpy(&samples[i], raw + i * 4u, 4);
                    if (!(std::fabs(samples[i]) <= kLoudestStoredSample)) return false;
                    samples[i] *= gain;
                } else {
                    const float v = (float)(int16_t)(raw[i * 2u] | raw[i * 2u + 1u] << 8);
                    samples[i] = gain == 1.0f ? v : std::clamp(std::round(v * gain), -32768.0f, 32767.0f);
                }
            }
            if (!keep(done, samples, run)) return false;
            done += run;
        }
        return true;
    }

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

constexpr int kLowestClipRate = 8000;
constexpr int kHighestClipRate = 192000;
constexpr uint32_t kLongestClipSeconds = 20;

class RateConverter {
public:
    RateConverter(int from, int to) {
        const int common = std::gcd(from, to);
        m_up = to / common;
        m_down = from / common;
        const double pass = kPassband * std::min(1.0, (double)to / from);
        m_taps.resize((size_t)m_up * kTaps);
        for (int phase = 0; phase < m_up; phase++) {
            float* const taps = &m_taps[(size_t)phase * kTaps];
            double sum = 0.0;
            for (int t = 0; t < kTaps; t++) {
                const double x = (double)(t - kTaps / 2 + 1) - (double)phase / m_up;
                const double turn = M_PI * x / (kTaps / 2);
                const double window = std::fabs(x) >= kTaps / 2 ? 0.0 : 0.42 + 0.5 * std::cos(turn) + 0.08 * std::cos(2.0 * turn);
                const double tap = window * (x == 0.0 ? pass : std::sin(M_PI * pass * x) / (M_PI * x));
                taps[t] = (float)tap;
                sum += tap;
            }
            for (int t = 0; t < kTaps; t++) taps[t] = (float)(taps[t] / sum);
        }
    }

    size_t framesFor(size_t in) const { return (in * (size_t)m_up + (size_t)m_down - 1) / (size_t)m_down; }

    float at(const std::vector<float>& in, size_t frame) const {
        const size_t position = frame * (size_t)m_down;
        const long first = (long)(position / (size_t)m_up) - kTaps / 2 + 1;
        const float* const taps = &m_taps[position % (size_t)m_up * kTaps];
        const long from = std::max(0L, -first), to = std::min<long>(kTaps, (long)in.size() - first);
        float sum = 0.0f;
        for (long t = from; t < to; t++) sum += in[(size_t)(first + t)] * taps[t];
        return sum;
    }

private:
    static constexpr int kTaps = 96;
    static constexpr double kPassband = 0.94;
    int m_up, m_down;
    std::vector<float> m_taps;
};

inline bool readClipAtOtherRate(WavReader& in, int sampleRate, float gain, Sampler::Clip& out) {
    if (in.sampleRate() < kLowestClipRate || in.sampleRate() > kHighestClipRate || sampleRate < kLowestClipRate
        || in.frames() > kLongestClipSeconds * (uint32_t)in.sampleRate()) return false;
    std::vector<float> source;
    if (!in.readInto(source)) return false;
    const RateConverter convert(in.sampleRate(), sampleRate);
    const size_t frames = convert.framesFor(source.size());
    if (frames > (size_t)out.track.maxSamples()) return false;
    int16_t run[1024];
    for (size_t done = 0; done < frames;) {
        const size_t n = std::min(frames - done, sizeof run / sizeof run[0]);
        for (size_t i = 0; i < n; i++) run[i] = (int16_t)std::clamp(std::round(convert.at(source, done + i) * gain), -32768.0f, 32767.0f);
        if (out.track.writeRange((int)done, run, (int)n) != 0) return false;
        done += n;
    }
    out.len = (int)frames;
    out.loaded = true;
    return true;
}

inline bool readClip(const std::string& path, int sampleRate, float gain, Sampler::Clip& out) {
    out.clear();
    WavReader in(path);
    if (!in.ok() || !in.integers() || in.frames() < 1) return false;
    if (in.sampleRate() != sampleRate) {
        if (readClipAtOtherRate(in, sampleRate, gain, out)) return true;
        out.clear();
        return false;
    }
    if (in.frames() > (uint32_t)out.track.maxSamples()) return false;
    if (!in.readInto(out.track, gain)) {
        out.clear();
        return false;
    }
    out.len = (int)in.frames();
    out.loaded = true;
    return true;
}

inline bool renderClip(CodedRenderer& coded, const CodedDrum& drum, int sampleRate, Sampler::Clip& out) {
    out.clear();
    std::vector<int16_t> hit;
    if (!coded.render(drum, sampleRate, hit) || hit.size() > (size_t)out.track.maxSamples()) return false;
    if (out.track.writeRange(0, hit.data(), (int)hit.size()) != 0) {
        out.clear();
        return false;
    }
    out.len = (int)hit.size();
    out.loaded = true;
    return true;
}

inline uint64_t clipFileBytes(const Sampler::Clip& clip) {
    return clip.loaded ? kWavHeaderBytes + 2ull * (uint64_t)clip.len : 0;
}

template <typename Out>
void copyTrack(const PoolTrack& track, int first, int count, Out& out) {
    float run[1024];
    for (int done = 0; done < count;) {
        const int n = std::min(count - done, (int)(sizeof run / sizeof run[0]));
        track.copyRange(first + done, n, run);
        out.putRun(run, (uint32_t)n);
        done += n;
    }
}

template <typename Out>
void copyTrack(const ClipTrack& track, int first, int count, Out& out) {
    int16_t run[1024];
    for (int done = 0; done < count;) {
        const int n = std::min(count - done, (int)(sizeof run / sizeof run[0]));
        track.copyRange(first + done, n, run);
        out.putRun(run, (uint32_t)n);
        done += n;
    }
}

inline bool writeClip(const std::string& path, const Sampler::Clip& clip, int sampleRate, SaveProgress& progress) {
    WavWriter out(path, sampleRate, false, (uint32_t)clip.len, &progress);
    copyTrack(clip.track, clip.origin, clip.len, out);
    return out.finish();
}

}

#endif
