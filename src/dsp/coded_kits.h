#pragma once

#include "sampler/coded_source.h"

#include <stddef.h>
#include <map>
#include <vector>

namespace aloop {

constexpr int kCodedSampleRate = 48000;

class CodedState {
public:
    CodedState();
    void *get() { return m_words.data(); }
    const void *get() const { return m_words.data(); }

private:
    std::vector<max_align_t> m_words;
};

class CodedKitPlayer final : public CodedPlayer {
public:
    CodedKitPlayer();
    void prepare(unsigned kit) override;
    void hit(const CodedDrum &drum, int strength) override;
    void choke(unsigned drum) override;
    void shape(int semitones, float decay) override;
    bool sounding() const override;
    bool working() const override { return m_busy || m_at < kBlock; }
    void addTo(float *mix, int frames) override;

private:
    static constexpr int kBlock = 32;
    CodedState m_state;
    float m_block[kBlock] = {};
    int m_at = kBlock;
    bool m_busy = false;
};

class CodedKitRenderer final : public CodedRenderer {
public:
    CodedDrum drum(unsigned kit, unsigned drum) override;
    bool render(const CodedDrum &drum, int sampleRate, std::vector<int16_t> &out) override;

private:
    float levelOfKit(unsigned kit);
    CodedState m_state;
    std::map<unsigned, float> m_levels;
};

}
