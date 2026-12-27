#pragma once

#include <stdint.h>
#include <vector>

namespace aloop {

constexpr unsigned kCodedDrums = 12;
constexpr int kCodedFirmStrength = 118;

struct CodedDrum {
    uint8_t kit = 0;
    uint8_t drum = 0;
    float level = 0.0f;
    bool present() const { return level > 0.0f; }
};

class CodedPlayer {
public:
    virtual ~CodedPlayer() = default;
    virtual void prepare(unsigned kit) = 0;
    virtual void hit(const CodedDrum &drum, int strength) = 0;
    virtual void choke(unsigned drum) = 0;
    virtual void shape(int semitones, float decay) = 0;
    virtual bool sounding() const = 0;
    virtual bool working() const = 0;
    virtual void addTo(float *mix, int frames) = 0;
};

class CodedRenderer {
public:
    virtual ~CodedRenderer() = default;
    virtual CodedDrum drum(unsigned kit, unsigned drum) = 0;
    virtual bool render(const CodedDrum &drum, int sampleRate, std::vector<int16_t> &out) = 0;
};

}
