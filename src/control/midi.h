#ifndef ALOOP_MIDI_H
#define ALOOP_MIDI_H

#include <atomic>
#include <cstdint>
#include <array>
#include <cstdio>
#include <string>
#include <unordered_map>
#include <mutex>

#include "ble_midi_status.h"

namespace aloop {

class AudioThread;
class LinkBridge;

struct ParamStore {
    static constexpr int MAX = 384;
    std::array<std::atomic<float>, MAX> value;
    std::array<float, MAX> defaultValue;
    std::array<bool, MAX> belongsToWhoeverHoldsIt{};
    std::array<std::atomic<float>, MAX> laidOver{};
    std::array<std::atomic<bool>, MAX> isLaidOver{};
    std::unordered_map<std::string, int> slot;
    std::mutex startupBindMtx;
    int count = 0;

    ParamStore() {
        for (auto& v : value) v.store(0.0f);
        for (auto& v : defaultValue) v = 0.0f;
    }

    void bind(const std::string& name, float defaultVal = 0.0f) {
        std::lock_guard<std::mutex> g(startupBindMtx);
        if (slot.find(name) == slot.end() && count >= MAX) std::fprintf(stderr, "[params] no room for %s\n", name.c_str());
        if (slot.find(name) == slot.end() && count < MAX) {
            int idx = count++;
            slot[name] = idx;
            defaultValue[idx] = defaultVal;
            value[idx].store(defaultVal, std::memory_order_relaxed);
        }
    }
    void bindHeld(const std::string& name, float restingVal = 0.0f) {
        bind(name, restingVal);
        const int idx = getSlot(name);
        if (idx >= 0) belongsToWhoeverHoldsIt[(size_t)idx] = true;
    }
    void resetToDefaults() {
        for (int i = 0; i < count; i++) if (!belongsToWhoeverHoldsIt[(size_t)i]) value[i].store(defaultValue[i], std::memory_order_relaxed);
    }
    void setByName(const std::string& name, float v) {
        auto it = slot.find(name);
        if (it != slot.end()) value[it->second].store(v, std::memory_order_release);
    }
    float get(const std::string& name, float def = 0.0f) const {
        auto it = slot.find(name);
        return it != slot.end() ? value[it->second].load(std::memory_order_relaxed) : def;
    }
    int getSlot(const std::string& name) const {
        auto it = slot.find(name);
        return it != slot.end() ? it->second : -1;
    }
    void setBySlot(int slotIdx, float v) {
        if (slotIdx >= 0) value[(size_t)slotIdx].store(v, std::memory_order_relaxed);
    }
    void publishBySlot(int slotIdx, float v) {
        if (slotIdx >= 0) value[(size_t)slotIdx].store(v, std::memory_order_release);
    }
    void publishBySlotIfChanged(int slotIdx, float v) {
        if (slotIdx >= 0 && value[(size_t)slotIdx].load(std::memory_order_relaxed) != v)
            value[(size_t)slotIdx].store(v, std::memory_order_release);
    }
    float getBySlot(int slotIdx, float def = 0.0f) const {
        return slotIdx >= 0 ? value[(size_t)slotIdx].load(std::memory_order_relaxed) : def;
    }
    void layOver(int slotIdx, float v) {
        if (slotIdx < 0) return;
        laidOver[(size_t)slotIdx].store(v, std::memory_order_relaxed);
        isLaidOver[(size_t)slotIdx].store(true, std::memory_order_release);
    }
    void liftOff(int slotIdx) {
        if (slotIdx >= 0) isLaidOver[(size_t)slotIdx].store(false, std::memory_order_release);
    }
    float heardBySlot(int slotIdx, float def = 0.0f) const {
        if (slotIdx < 0) return def;
        const size_t at = (size_t)slotIdx;
        return (isLaidOver[at].load(std::memory_order_acquire) ? laidOver[at] : value[at]).load(std::memory_order_relaxed);
    }
    template <typename F> void forEachKept(F&& f) const { for (auto& kv : slot) if (!belongsToWhoeverHoldsIt[(size_t)kv.second]) f(kv.first, kv.second); }
    template <typename F> void forEach(F&& f) const { for (auto& kv : slot) f(kv.first, kv.second); }
};

void bindControlParams(ParamStore& ps);

void runMidiLoop(ParamStore& ps, const char* device, class AudioThread* audioForLedLevels, class LinkBridge* linkForTempoPropose, const std::atomic<bool>& run);

int controlSurfaceCard();

constexpr int kUsbInterruptThreadPriority = 50;
constexpr int kMidiInputPriority = kUsbInterruptThreadPriority - 10;
constexpr int kMidiClockPriority = kUsbInterruptThreadPriority - 9;

struct MidiStats {
    uint64_t events = 0;
    uint64_t injected = 0;
    uint32_t maxInputUs = 0;
    uint32_t maxLedUs = 0;
    uint64_t ledDeferred = 0;
};

MidiStats midiStats();

BleMidiStatus bleMidiStatus();

void raiseMidiInputPriority(int audioPriority);

}
#endif
