#ifndef ALOOP_INSTRUMENT_ROUTE_H
#define ALOOP_INSTRUMENT_ROUTE_H

#include <atomic>
#include <cstdint>
#include <string>

#include "alsa_device_select.h"
#include "audio_setup.h"

namespace aloop {

inline std::string cardIdAtIndex(int index, const std::string& procRoot = "/proc/asound") {
    if (index < 0) return "";
    return readFirstLine(procRoot + "/card" + std::to_string(index) + "/id");
}

inline bool cardIdPresent(const std::string& id, const std::string& procRoot = "/proc/asound") {
    if (id.empty()) return false;
    for (int i = 0; i < 32; i++)
        if (readFirstLine(procRoot + "/card" + std::to_string(i) + "/id") == id) return true;
    return false;
}

inline std::string desiredInstrumentCardId(const std::string& configured, const std::string& instrumentMatch,
                                           const std::string& ko2Match, const std::string& excludeDevice,
                                           const std::string& procRoot = "/proc/asound") {
    if (audioInterfaceCards(excludeDevice, procRoot, { configured, instrumentMatch }).empty()) return "";
    const std::string dev = selectAudioInterface(configured, instrumentMatch, ko2Match, excludeDevice, false, procRoot);
    return cardIdAtIndex(cardIndexOfDevice(dev, procRoot), procRoot);
}

template <typename Device>
class InstrumentRoute {
public:
    explicit InstrumentRoute(Device* initial) : active_(initial) {}

    Device* active() const { return active_.load(std::memory_order_acquire); }

    bool hasStaged() const { return staged_.load(std::memory_order_acquire) != nullptr; }

    bool failed() const { return failed_.load(std::memory_order_acquire); }

    void markFailed() { failed_.store(true, std::memory_order_release); }

    void markHealthy() { failed_.store(false, std::memory_order_release); }

    bool stage(Device* next) {
        if (hasStaged() || retired_.load(std::memory_order_acquire) != nullptr) return false;
        staged_.store(next, std::memory_order_release);
        return true;
    }

    Device* swapIfStaged() {
        if (!staged_.load(std::memory_order_acquire)) return nullptr;
        Device* next = staged_.exchange(nullptr, std::memory_order_acq_rel);
        if (!next) return nullptr;
        Device* prev = active_.exchange(next, std::memory_order_acq_rel);
        retired_.store(prev, std::memory_order_release);
        failed_.store(false, std::memory_order_release);
        return next;
    }

    Device* reap() { return retired_.exchange(nullptr, std::memory_order_acq_rel); }

private:
    std::atomic<Device*> active_;
    std::atomic<Device*> staged_{nullptr};
    std::atomic<Device*> retired_{nullptr};
    std::atomic<bool> failed_{false};
};

class StandbyRetry {
public:
    static constexpr int64_t kRefusedForMicros = 10000000;

    bool mayTry(const std::string& wanted, int64_t nowMicros) const {
        return wanted != m_refused || nowMicros - m_refusedAt >= kRefusedForMicros;
    }

    void refused(const std::string& wanted, int64_t nowMicros) {
        m_refused = wanted;
        m_refusedAt = nowMicros;
    }

private:
    std::string m_refused;
    int64_t m_refusedAt = 0;
};

template <typename Device, typename Open, typename Close>
inline bool followRoute(InstrumentRoute<Device>& route, const std::string& desiredCardId,
                        Open open, Close close, const std::string& procRoot = "/proc/asound") {
    if (Device* old = route.reap()) close(old);
    if (desiredCardId.empty() || route.hasStaged()) return false;
    const Device* cur = route.active();
    const bool present = cur && (cur->cardId.find(kSplitDeviceSeparator) == std::string::npos ? cardIdPresent(cur->cardId, procRoot)
                                                                                             : routeKeyPresent(cur->cardId, procRoot));
    if (cur && cur->cardId == desiredCardId && present && !route.failed()) return false;
    Device* next = open(desiredCardId);
    if (!next) return false;
    if (!route.stage(next)) {
        close(next);
        return false;
    }
    return true;
}

template <typename Device, typename Open, typename Close>
inline bool adoptRoute(InstrumentRoute<Device>& route, const std::string& desiredCardId,
                       Open open, Close close, const std::string& procRoot = "/proc/asound") {
    followRoute(route, desiredCardId, open, close, procRoot);
    return route.swapIfStaged() != nullptr;
}

}

#endif
