#ifndef ALOOP_LIVE_VOLUME_H
#define ALOOP_LIVE_VOLUME_H

#include "volume_shaper.h"

#include <cstddef>
#include <vector>

namespace aloop {

class LiveVolume {
public:
    explicit LiveVolume(int blockFrames) : m_gain((size_t)blockFrames, 1.0f) {}

    void beat(const SongBeat& song, double phase, double advance) { m_span = song.spanEndingAt(phase, advance); }

    void shapeInputs(const VolumeEffects& effects, float* frames, int n, int channels, float* wideFrames, int wideFrameCount) {
        for (int c = 0; c < kInputsWithEffects && c < channels; c++) {
            if (!prepare(effects, 1 + c, n)) continue;
            for (int i = 0; i < n; i++) frames[(size_t)i * (size_t)channels + (size_t)c] *= m_gain[(size_t)i];
            for (int i = 0; i < wideFrameCount; i++) wideFrames[(size_t)i * (size_t)channels + (size_t)c] *= m_gain[(size_t)(i < n ? i : n - 1)];
        }
    }

    void shapeWhatIsHeard(const VolumeEffects& effects, const float* take, float* cue, float* audience, float* besideTheTake, int n) {
        if (!prepare(effects, 0, n)) return;
        for (int i = 0; i < n; i++) {
            const float gain = m_gain[(size_t)i];
            cue[i] += (gain - 1.0f) * take[i];
            audience[i] *= gain;
            besideTheTake[i] *= gain;
        }
    }

private:
    bool prepare(const VolumeEffects& effects, int which, int n) {
        VolumeShaper& shaper = m_shapers[which];
        const int host = kLiveEffectsHost + which;
        const bool on = effects.liveIsOn();
        if (shaper.resting() && (!on || effects.inUse(host) == 0u)) return false;
        shaper.take(effects, host, on);
        shaper.levels(m_span, m_gain.data(), n);
        return true;
    }

    VolumeShaper m_shapers[1 + kInputsWithEffects];
    std::vector<float> m_gain;
    EffectSpan m_span = { 0.0, 0.0, volume_shapes::kLongestEdgeBeats };
};

}

#endif
