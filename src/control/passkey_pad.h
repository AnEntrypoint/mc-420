#ifndef ALOOP_PASSKEY_PAD_H
#define ALOOP_PASSKEY_PAD_H

#include "apc_leds.h"

#include <bitset>
#include <cstdint>

namespace aloop {

constexpr int kPasskeyDigits = 6;
constexpr int kPasskeyPadNotes[10] = { 11, 34, 35, 36, 26, 27, 28, 18, 19, 20 };

class PasskeyPad {
public:
    bool active() const { return active_; }

    void show(bool wanted) {
        if (wanted && !active_) { entered_ = 0; count_ = 0; }
        active_ = wanted;
    }

    static bool covers(int note) { return note >= 0 && note < kApcRows * kApcCols && note != kApcPadAutomation; }

    bool takesRelease(int note) {
        const bool taken = covers(note) && pressed_.test((size_t)note);
        if (taken) pressed_.reset((size_t)note);
        return taken;
    }

    bool press(int note, uint32_t& passkey) {
        if (covers(note)) pressed_.set((size_t)note);
        for (int digit = 0; digit < 10; digit++) {
            if (kPasskeyPadNotes[digit] != note) continue;
            entered_ = entered_ * 10 + (uint32_t)digit;
            if (++count_ < kPasskeyDigits) return false;
            passkey = entered_;
            entered_ = 0;
            count_ = 0;
            return true;
        }
        return false;
    }

    uint8_t light(int note) const {
        for (int digitNote : kPasskeyPadNotes) if (digitNote == note) return kLedYellow;
        return note < count_ ? kLedGreen : kLedOff;
    }

private:
    bool active_ = false;
    uint32_t entered_ = 0;
    int count_ = 0;
    std::bitset<kApcRows * kApcCols> pressed_;
};

}

#endif
