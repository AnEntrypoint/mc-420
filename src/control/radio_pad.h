#ifndef ALOOP_RADIO_PAD_H
#define ALOOP_RADIO_PAD_H

#include "press_times.h"
#include "apc_leds.h"
#include "ble_midi_status.h"

#include <climits>
#include <cstdint>

namespace aloop {

constexpr unsigned kRadioWakeHoldMs = pressTime(1000);
constexpr unsigned kRadioPairHoldMs = pressTime(3000);
constexpr unsigned kRadioResultMs = 3000;
constexpr int kRadioLightNone = -1;

enum class RadioRequest : uint8_t { None, WakeWifi, PairBluetooth, CancelPairing };

class RadioPad {
public:
    explicit RadioPad(bool pairsBluetooth = true) : lastStage_(pairsBluetooth ? 2 : 1) {}

    void press(unsigned nowMs, bool pairingUnderway) {
        held_ = true;
        interrupted_ = false;
        stage_ = 0;
        pressMs_ = nowMs;
        resultUntilMs_ = 0;
        if (pairingUnderway) {
            cancelOwed_ = true;
            interrupted_ = true;
        }
    }

    void release() { held_ = false; }

    void interrupt() { if (held_) interrupted_ = true; }

    RadioRequest poll(unsigned nowMs) {
        if (cancelOwed_) {
            cancelOwed_ = false;
            return RadioRequest::CancelPairing;
        }
        if (!held_ || interrupted_) return RadioRequest::None;
        const unsigned heldMs = nowMs - pressMs_;
        if (stage_ == 0 && heldMs >= kRadioWakeHoldMs) { stage_ = 1; return RadioRequest::WakeWifi; }
        if (stage_ == 1 && lastStage_ == 2 && heldMs >= kRadioPairHoldMs) { stage_ = 2; return RadioRequest::PairBluetooth; }
        return RadioRequest::None;
    }

    unsigned msUntilNextStage(unsigned nowMs) const {
        if (cancelOwed_) return 0;
        if (!held_ || interrupted_ || stage_ >= lastStage_) return UINT_MAX;
        const unsigned due = pressMs_ + (stage_ == 0 ? kRadioWakeHoldMs : kRadioPairHoldMs);
        const int left = (int)(due - nowMs);
        return left > 0 ? (unsigned)left : 0;
    }

    void showResult(bool paired, unsigned nowMs) {
        resultPaired_ = paired;
        resultUntilMs_ = nowMs + kRadioResultMs;
        if (!resultUntilMs_) resultUntilMs_ = 1;
    }

    unsigned msUntilLightChange(unsigned nowMs) const {
        if (!resultUntilMs_) return UINT_MAX;
        const int left = (int)(resultUntilMs_ - nowMs);
        return left > 0 ? (unsigned)left : UINT_MAX;
    }

    int light(unsigned nowMs, BlePairing pairing) const {
        if (held_ && !interrupted_ && stage_ == 1) return kLedGreen;
        if (held_ && !interrupted_ && stage_ == 2) return kLedYellowBlink;
        if (blePairingUnderway(pairing)) return kLedYellowBlink;
        if (resultUntilMs_ && (int)(resultUntilMs_ - nowMs) > 0) return resultPaired_ ? kLedGreen : kLedRed;
        return kRadioLightNone;
    }

private:
    unsigned pressMs_ = 0;
    unsigned resultUntilMs_ = 0;
    uint8_t stage_ = 0;
    uint8_t lastStage_;
    bool held_ = false;
    bool interrupted_ = false;
    bool cancelOwed_ = false;
    bool resultPaired_ = false;
};

}

#endif
