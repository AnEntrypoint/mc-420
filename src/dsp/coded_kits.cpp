#include "coded_kits.h"

#include "coded_drum_machine.h"
#include "sampler/sampler.h"

#include <algorithm>
#include <cmath>

namespace aloop {

static_assert(kCodedDrums == CODED_DRUMS, "the sampler and the coded drums count the same drums");

namespace {

constexpr uint32_t kSeed = 9;
constexpr int kPrepareBlocksAtMost = 8192;
constexpr int kKickDrum = 0;
constexpr int kHardest = 127;
constexpr int kLevelWindow = kCodedSampleRate / 20;
constexpr int kLevelHop = kCodedSampleRate / 40;
constexpr double kKickLoudestWindowDb = -13.9;
constexpr int kSilentBelow = 4;
constexpr int kControlMiddle = 8192;
constexpr int kControlTop = 16383;
constexpr float kControlRest = 0.03f;
constexpr float kTuneReach = 24.0f;
constexpr unsigned kTuneControl = 0;
constexpr unsigned kDecayControl = 1;

int controlOf(float twoSided) {
    if (twoSided == 0.0f) return kControlMiddle;
    const float raw = std::copysign(std::fabs(twoSided) * (1.0f - kControlRest) + kControlRest, twoSided);
    return raw > 0.0f ? kControlMiddle + (int)std::lround(raw * (float)(kControlTop - kControlMiddle))
                      : kControlMiddle + (int)std::lround(raw * (float)kControlMiddle);
}

void startPrepared(void *state, unsigned kit) {
    coded_drums_start(state, kit, kSeed);
    float silence[CODED_BLOCK];
    for (int block = 0; block < kPrepareBlocksAtMost && coded_drums_preparing(state); block++) coded_drums_render(state, silence);
}

std::vector<float> strike(void *state, unsigned kit, unsigned drum, int strength) {
    startPrepared(state, kit);
    coded_drums_hit(state, drum, (unsigned)strength, 1.0f);
    std::vector<float> out;
    float block[CODED_BLOCK];
    while (coded_drums_sounding(state) && (int)out.size() + CODED_BLOCK <= Sampler::DRUM_MAX) {
        coded_drums_render(state, block);
        out.insert(out.end(), block, block + CODED_BLOCK);
    }
    return out;
}

}

CodedState::CodedState() {
    static const bool tables = (coded_drums_tables(), true);
    (void)tables;
    m_words.resize((coded_drums_state_size() + sizeof(max_align_t) - 1) / sizeof(max_align_t));
}

CodedKitPlayer::CodedKitPlayer() { coded_drums_start(m_state.get(), 0, kSeed); }

void CodedKitPlayer::prepare(unsigned kit) {
    coded_drums_kit(m_state.get(), kit);
    m_busy = true;
}

void CodedKitPlayer::shape(int semitones, float decay) {
    const int tune = controlOf(std::clamp((float)semitones / kTuneReach, -1.0f, 1.0f));
    const int shorter = controlOf(-std::clamp(decay, 0.0f, 1.0f));
    for (unsigned d = 0; d < kCodedDrums; d++) {
        coded_drums_control(m_state.get(), d, kTuneControl, tune);
        coded_drums_control(m_state.get(), d, kDecayControl, shorter);
    }
}

void CodedKitPlayer::hit(const CodedDrum &drum, int strength) {
    coded_drums_kit(m_state.get(), drum.kit);
    coded_drums_hit(m_state.get(), drum.drum, (unsigned)std::clamp(strength, 1, kHardest), drum.level);
    m_busy = true;
}

void CodedKitPlayer::choke(unsigned drum) { coded_drums_choke(m_state.get(), drum); }

bool CodedKitPlayer::sounding() const { return coded_drums_sounding(m_state.get()); }

void CodedKitPlayer::addTo(float *mix, int frames) {
    static_assert(kBlock == CODED_BLOCK, "the player holds one block of the coded drums");
    for (int done = 0; done < frames;) {
        if (m_at == kBlock) {
            if (!m_busy) return;
            coded_drums_render(m_state.get(), m_block);
            m_at = 0;
            m_busy = coded_drums_sounding(m_state.get()) || coded_drums_preparing(m_state.get());
        }
        const int n = std::min(frames - done, kBlock - m_at);
        for (int i = 0; i < n; i++) mix[done + i] += m_block[m_at + i];
        m_at += n;
        done += n;
    }
}

float CodedKitRenderer::levelOfKit(unsigned kit) {
    const auto known = m_levels.find(kit);
    if (known != m_levels.end()) return known->second;
    const std::vector<float> kick = strike(m_state.get(), kit, kKickDrum, kHardest);
    double loudest = 0.0;
    for (size_t from = 0; from < kick.size(); from += kLevelHop) {
        const size_t to = std::min(from + kLevelWindow, kick.size());
        double sum = 0.0;
        for (size_t i = from; i < to; i++) sum += (double)kick[i] * kick[i];
        loudest = std::max(loudest, sum / kLevelWindow);
    }
    const float level = loudest > 0.0 ? (float)std::pow(10.0, (kKickLoudestWindowDb - 10.0 * std::log10(loudest)) / 20.0) : 0.0f;
    m_levels[kit] = level;
    return level;
}

CodedDrum CodedKitRenderer::drum(unsigned kit, unsigned drum) {
    if (drum >= kCodedDrums || !coded_drums_has_kit(kit)) return CodedDrum{};
    return CodedDrum{ (uint8_t)kit, (uint8_t)drum, levelOfKit(kit) };
}

bool CodedKitRenderer::render(const CodedDrum &drum, int sampleRate, std::vector<int16_t> &out) {
    out.clear();
    if (sampleRate != kCodedSampleRate || !drum.present()) return false;
    const std::vector<float> hit = strike(m_state.get(), drum.kit, drum.drum, kCodedFirmStrength);
    for (const float x : hit) out.push_back((int16_t)std::lrint(std::clamp(x * drum.level, -1.0f, 1.0f) * 32767.0f));
    while (!out.empty() && std::abs((int)out.back()) < kSilentBelow) out.pop_back();
    const int fade = std::min((int)out.size(), (int)Sampler::EDGE_FADE);
    for (int i = 0; i < fade; i++) out[out.size() - 1 - i] = (int16_t)(out[out.size() - 1 - i] * i / fade);
    return !out.empty();
}

}
