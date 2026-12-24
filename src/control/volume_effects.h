#ifndef ALOOP_VOLUME_EFFECTS_H
#define ALOOP_VOLUME_EFFECTS_H

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aloop {

enum class VolumeEffect : uint8_t { Pump, Gate, Offbeat, Gallop, Tremolo, Shorten, Swell, Drops };

constexpr int kVolumeEffects = 8;
constexpr int kVolumeEffectLoops = 20;
constexpr int kLiveEffectsHost = kVolumeEffectLoops;
constexpr int kFirstInputEffectsHost = kLiveEffectsHost + 1;
constexpr int kInputsWithEffects = 2;
constexpr int kVolumeEffectHosts = kFirstInputEffectsHost + kInputsWithEffects;

inline constexpr const char* kVolumeEffectNames[kVolumeEffects] = { "pump", "gate", "offbeat", "gallop", "tremolo", "shorten", "swell", "drops" };

class VolumeEffects {
public:
    void set(int host, int effect, float amount) {
        m_amount[host][effect].store(amount, std::memory_order_relaxed);
        const uint32_t bit = 1u << effect;
        if (amount > 0.0f) m_inUse[host].fetch_or(bit, std::memory_order_release);
        else m_inUse[host].fetch_and(~bit, std::memory_order_release);
    }
    void switchLive(bool on) { m_liveIsOn.store(on, std::memory_order_release); }

    uint32_t inUse(int host) const { return m_inUse[host].load(std::memory_order_acquire); }
    float amount(int host, int effect) const { return m_amount[host][effect].load(std::memory_order_relaxed); }
    bool liveIsOn() const { return m_liveIsOn.load(std::memory_order_acquire); }

    void audioPlaysThem() { m_areHeard.store(true, std::memory_order_release); }
    bool areHeard() const { return m_areHeard.load(std::memory_order_acquire); }

private:
    std::atomic<float> m_amount[kVolumeEffectHosts][kVolumeEffects] = {};
    std::atomic<uint32_t> m_inUse[kVolumeEffectHosts] = {};
    std::atomic<bool> m_liveIsOn{false};
    std::atomic<bool> m_areHeard{false};
};

inline VolumeEffects& volumeEffects() {
    static VolumeEffects effects;
    return effects;
}

}

#endif
