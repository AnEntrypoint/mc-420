#ifndef ALOOP_BLE_REQUESTS_H
#define ALOOP_BLE_REQUESTS_H

#include "ble_midi_status.h"
#include "remote_midi.h"

#include <atomic>
#include <cstdint>

namespace aloop {

constexpr uint32_t kBlePasskeyLimit = 1000000;

class BleRequests {
public:
    void requestPairing() { action_.store(kPair, std::memory_order_release); wakeControlLoop(); }
    void cancelPairing() { action_.store(kCancel, std::memory_order_release); wakeControlLoop(); }

    bool enterPasskey(uint32_t sixDigits) {
        if (sixDigits >= kBlePasskeyLimit) return false;
        passkey_.store(sixDigits, std::memory_order_release);
        wakeControlLoop();
        return true;
    }

    void forget(const BleKeyboard& k) {
        uint64_t packed = kForgetValid | (uint64_t)k.addressType << 48;
        for (int i = 0; i < 6; i++) packed |= (uint64_t)k.address[i] << (8 * i);
        forget_.store(packed, std::memory_order_release);
        wakeControlLoop();
    }

    template <class Pair, class Cancel, class Passkey, class Forget>
    void take(Pair&& pair, Cancel&& cancel, Passkey&& passkey, Forget&& forget) {
        const int action = action_.load(std::memory_order_relaxed) ? action_.exchange(kNone, std::memory_order_acquire) : kNone;
        if (action == kPair) pair();
        if (action == kCancel) cancel();
        if (passkey_.load(std::memory_order_relaxed) != kNoPasskey) {
            const uint32_t digits = passkey_.exchange(kNoPasskey, std::memory_order_acquire);
            if (digits != kNoPasskey) passkey(digits);
        }
        if (forget_.load(std::memory_order_relaxed)) {
            const uint64_t packed = forget_.exchange(0, std::memory_order_acquire);
            BleKeyboard k;
            k.addressType = (uint8_t)(packed >> 48);
            for (int i = 0; i < 6; i++) k.address[i] = (uint8_t)(packed >> (8 * i));
            if (packed) forget(k);
        }
    }

private:
    static constexpr int kNone = 0, kPair = 1, kCancel = 2;
    static constexpr uint32_t kNoPasskey = UINT32_MAX;
    static constexpr uint64_t kForgetValid = 1ull << 56;

    static void wakeControlLoop() { remoteMidiQueue().push(nullptr, 0); }

    std::atomic<int> action_{kNone};
    std::atomic<uint32_t> passkey_{kNoPasskey};
    std::atomic<uint64_t> forget_{0};
};

inline BleRequests& bleRequests() {
    static BleRequests requests;
    return requests;
}

}

#endif
