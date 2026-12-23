#ifndef ALOOP_BLE_MIDI_TIMELINE_H
#define ALOOP_BLE_MIDI_TIMELINE_H

#include "ble_midi_packet.h"

#include <array>
#include <cstdint>
#include <climits>
#include <cstdlib>
#include <cstring>

namespace aloop {

constexpr int64_t kBleStampPeriodMs = 8192;
constexpr int64_t kBleStampQuantumUs = 1000;
constexpr int64_t kBleOffsetRisePerSecondUs = 100;
constexpr int64_t kBleUntrustedStampUs = 250000;
constexpr unsigned kBleUntrustedStreak = 8;
constexpr unsigned kBleRestartsBeforeDistrust = 3;
constexpr int64_t kBleRestartMemoryUs = 60000000;

struct BleTimedEvent {
    int64_t dueUs;
    int64_t pressUs;
    uint8_t bytes[kBleEventBytes];
    uint8_t size;
};

class BleMidiTimeline {
public:
    void reset(int64_t holdUs, bool dejitter) {
        holdUs_ = holdUs;
        dejitter_ = dejitter;
        anchored_ = false;
        offsetUs_ = 0;
        lastDueUs_ = 0;
        untrustedStreak_ = 0;
        stampsTrusted_ = true;
        restarts_ = 0;
        lastRestartUs_ = 0;
        lastSampleUs_ = 0;
        late_ = 0;
        onTime_ = 0;
        maxHeldUs_ = 0;
    }

    void setHold(int64_t holdUs) { holdUs_ = holdUs; }

    BleTimedEvent place(const BleMidiEvent& e, int64_t arrivalUs) {
        BleTimedEvent out{ arrivalUs, arrivalUs, {}, e.size };
        std::memcpy(out.bytes, e.bytes, sizeof out.bytes);
        const int64_t senderUs = unwrap(e.stampMs, arrivalUs) * 1000;
        const int64_t sampleUs = arrivalUs - senderUs;
        if (anchored_ && std::llabs(sampleUs - offsetUs_) > kBleUntrustedStampUs) {
            if (++untrustedStreak_ >= kBleUntrustedStreak) restartWindow(arrivalUs, sampleUs);
            else return deliverNow(out, arrivalUs);
        } else {
            untrustedStreak_ = 0;
            observe(arrivalUs, sampleUs);
        }
        const int64_t pressUs = senderUs + offsetUs_;
        out.pressUs = pressUs < arrivalUs ? pressUs : arrivalUs;
        if (!dejitter_ || !stampsTrusted_) return deliverNow(out, arrivalUs);
        int64_t due = pressUs + holdUs_;
        if (due < arrivalUs) {
            due = arrivalUs;
            late_++;
        } else {
            onTime_++;
        }
        if (due < lastDueUs_) due = lastDueUs_;
        if (due - arrivalUs > maxHeldUs_) maxHeldUs_ = due - arrivalUs;
        lastDueUs_ = due;
        out.dueUs = due;
        return out;
    }

    int64_t holdUs() const { return holdUs_; }
    int64_t offsetUs() const { return offsetUs_; }
    bool anchored() const { return anchored_; }
    bool stampsTrusted() const { return stampsTrusted_; }
    unsigned late() const { return late_; }
    unsigned onTime() const { return onTime_; }
    int64_t maxHeldUs() const { return maxHeldUs_; }

private:
    int64_t holdUs_ = 0;
    int64_t lastSampleUs_ = 0;
    int64_t offsetUs_ = 0;
    int64_t lastSenderMs_ = 0;
    int64_t lastDueUs_ = 0;
    int64_t maxHeldUs_ = 0;
    unsigned untrustedStreak_ = 0;
    unsigned restarts_ = 0;
    int64_t lastRestartUs_ = 0;
    unsigned late_ = 0;
    unsigned onTime_ = 0;
    bool anchored_ = false;
    bool dejitter_ = true;
    bool stampsTrusted_ = true;

    int64_t unwrap(uint16_t stampMs, int64_t arrivalUs) {
        const int64_t expectedMs = anchored_ ? (arrivalUs - offsetUs_) / 1000 : arrivalUs / 1000;
        int64_t base = expectedMs - (((expectedMs % kBleStampPeriodMs) + kBleStampPeriodMs) % kBleStampPeriodMs);
        int64_t best = base + (int64_t)(stampMs & kBleMidiStampMask);
        if (best - expectedMs > kBleStampPeriodMs / 2) best -= kBleStampPeriodMs;
        else if (expectedMs - best > kBleStampPeriodMs / 2) best += kBleStampPeriodMs;
        lastSenderMs_ = best;
        return best;
    }

    void observe(int64_t arrivalUs, int64_t sampleUs) {
        if (!anchored_) {
            offsetUs_ = sampleUs;
        } else {
            const int64_t risen = offsetUs_ + (arrivalUs - lastSampleUs_) * kBleOffsetRisePerSecondUs / 1000000;
            offsetUs_ = sampleUs < risen ? sampleUs : risen;
        }
        lastSampleUs_ = arrivalUs;
        anchored_ = true;
    }

    void restartWindow(int64_t arrivalUs, int64_t sampleUs) {
        restarts_ = restarts_ && arrivalUs - lastRestartUs_ < kBleRestartMemoryUs ? restarts_ + 1 : 1;
        lastRestartUs_ = arrivalUs;
        if (restarts_ >= kBleRestartsBeforeDistrust) stampsTrusted_ = false;
        anchored_ = false;
        untrustedStreak_ = 0;
        lastDueUs_ = 0;
        observe(arrivalUs, sampleUs);
    }

    BleTimedEvent deliverNow(BleTimedEvent out, int64_t arrivalUs) {
        out.dueUs = arrivalUs < lastDueUs_ ? lastDueUs_ : arrivalUs;
        lastDueUs_ = out.dueUs;
        return out;
    }
};

template <size_t Capacity>
class BleEventQueue {
public:
    bool push(const BleTimedEvent& e) {
        if (count_ == Capacity) return false;
        items_[(head_ + count_) % Capacity] = e;
        count_++;
        return true;
    }
    bool empty() const { return count_ == 0; }
    size_t size() const { return count_; }
    const BleTimedEvent& front() const { return items_[head_]; }
    void pop() { head_ = (head_ + 1) % Capacity; count_--; }
    void clear() { head_ = 0; count_ = 0; }
    int64_t nextDueUs() const { return count_ ? items_[head_].dueUs : INT64_MAX; }

private:
    std::array<BleTimedEvent, Capacity> items_{};
    size_t head_ = 0;
    size_t count_ = 0;
};

}

#endif
