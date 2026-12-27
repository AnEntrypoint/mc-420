#ifndef ALOOP_KEYBOARD_LINK_H
#define ALOOP_KEYBOARD_LINK_H

#include "keyboard_screen.h"

#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>

namespace aloop {

class KeyboardLink {
public:
    static constexpr int64_t kSilenceEndsMicros = 3000000;
    static constexpr size_t kAnnounceFrame = 12;
    static constexpr int64_t kBeatEveryMicros = 503000;
    static constexpr long kBeatsNamed = 128;
    static constexpr long kBeatParts = 1024;
    static constexpr size_t kBeatFrame = 13;

    bool open() const { return session_ != 0; }
    bool controlsAreOurs() const { return open() && (state_ & kControlsOurs); }

    static bool isOurs(const uint8_t* midi, size_t n) {
        static constexpr uint8_t kStarts[] = { 0xF0, 0x7D, 0x4D, 0x34, 1 };
        return n > sizeof kStarts + 1 && std::memcmp(midi, kStarts, sizeof kStarts) == 0;
    }
    static bool isHello(const uint8_t* midi, size_t n) { return n == kKeyboardFrame && midi[5] == kHello && (midi[6] == kModelPro || midi[6] == kModelElite); }
    double partnerBpm() const { return open() ? partnerBpm10_ / 10.0 : 0.0; }
    const uint8_t* newFaderPlaces() {
        const bool areNew = placesAreNew_;
        placesAreNew_ = false;
        return areNew ? faderPlaces_.data() : nullptr;
    }
    bool partnerPlays() const { return open() && partnerPlays_ && partnerBpm10_ > 0; }
    double takeNewTempo() {
        const int bpm10 = std::exchange(newBpm10_, 0);
        return partnerPlays() ? bpm10 / 10.0 : 0.0;
    }

    bool receive(const uint8_t* midi, size_t n, int64_t nowMicros, unsigned freshSession) {
        if (n != kKeyboardFrame || midi[n - 1] != 0xF7) return false;
        const uint8_t type = midi[5], *payload = midi + 6;
        if (type == kHello) {
            if (!isHello(midi, n)) return false;
            const unsigned theirs = payload[1] | (unsigned)payload[2] << 7;
            if (!open() || theirs != session_) {
                begin(freshSession);
                forgetTheirTempo();
            }
            heardAtMicros_ = nowMicros;
            announceOwed_ = true;
            state_ = payload[3];
            return true;
        }
        if (!open()) return false;
        heardAtMicros_ = nowMicros;
        if (type == kMode) state_ = (uint8_t)((state_ & ~kControlsOurs) | (payload[0] & kControlsOurs));
        if (type == kRefresh) begin(freshSession);
        if (type == kTempo) hearTempo(payload[0] | payload[1] << 7, payload[2] & 1);
        if (type == kPlaces) {
            std::copy_n(payload, faderPlaces_.size(), faderPlaces_.begin());
            placesAreNew_ = true;
        }
        return type == kMode || type == kRefresh || type == kPlaces;
    }

    bool wentSilent(int64_t nowMicros) const { return open() && nowMicros - heardAtMicros_ > kSilenceEndsMicros; }
    void end() { *this = KeyboardLink(); }

    template <class Send>
    bool answered(size_t room, Send&& send) {
        if (!open() || !announceOwed_) return true;
        const uint8_t frame[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, kAnnounce, 0, (uint8_t)(session_ & 127), (uint8_t)(session_ >> 7), frames_, 0, 0xF7 };
        static_assert(sizeof frame == kAnnounceFrame);
        if (room < sizeof frame) return false;
        send(frame, sizeof frame);
        announceOwed_ = false;
        return true;
    }

    bool screenDue(int64_t nowMicros) const { return nowMicros >= screen_.nextFrameAtMicros(); }
    int64_t screenDueAt() const { return screen_.nextFrameAtMicros(); }

    template <class Send>
    int64_t sendScreen(const KeyboardView& view, int64_t nowMicros, int64_t intervalMicros, Send&& send) {
        return screen_.serve(view, controlsAreOurs(), nowMicros, intervalMicros, [&](const uint8_t* midi, size_t n) {
            send(midi, n);
            frames_ = (uint8_t)((frames_ + 1) & 127);
        });
    }

    bool wantsTheBeat() const { return open() && (state_ & kWantsTheBeat) && screen_.toldTheStates(); }
    int64_t beatDueAt() const { return beatDueAt_; }

    template <class Send>
    void sendBeat(double beat, double bpm, int64_t nowMicros, Send&& send) {
        const auto wrapped = (long)std::floor(std::fmod(beat, (double)kBeatsNamed) * kBeatParts + 0.5);
        const long at = ((wrapped % (kBeatsNamed * kBeatParts)) + kBeatsNamed * kBeatParts) % (kBeatsNamed * kBeatParts);
        const long tempo = std::lround(std::clamp(bpm, 1.0, 999.0) * 1000.0);
        const auto low = [](long v, int shift) { return (uint8_t)(v >> shift & 127); };
        const uint8_t frame[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, kBeat, low(tempo, 0), low(tempo, 7), low(tempo, 14), low(at, 0), low(at, 7), low(at, 14), 0xF7 };
        send(frame, sizeof frame);
        frames_ = (uint8_t)((frames_ + 1) & 127);
        temposWeTold_[nextTold_++ % temposWeTold_.size()] = (int)((tempo + 50) / 100);
        beatDueAt_ = nowMicros + kBeatEveryMicros;
    }

    template <class Send>
    void sayGoodbye(Send&& send) {
        const uint8_t frame[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, kBye, 0xF7 };
        if (open()) send(frame, sizeof frame);
        end();
    }

private:
    enum : uint8_t { kAnnounce = 0x01, kBeat = 0x17, kBye = 0x0F, kHello = 0x41, kMode = 0x42, kTempo = 0x43, kRefresh = 0x45, kPlaces = 0x46 };
    enum : uint8_t { kModelPro = 2, kModelElite = 3, kControlsOurs = 1, kWantsTheBeat = 8 };
    static constexpr size_t kKeyboardFrame = 11;

    void forgetTheirTempo() {
        partnerBpm10_ = newBpm10_ = 0;
        partnerPlays_ = false;
        temposWeTold_ = {};
    }

    void hearTempo(int bpm10, bool plays) {
        const bool said = plays && (!partnerPlays_ || bpm10 != partnerBpm10_);
        const bool ours = std::find(temposWeTold_.begin(), temposWeTold_.end(), bpm10) != temposWeTold_.end();
        partnerBpm10_ = bpm10;
        partnerPlays_ = plays;
        if (said) newBpm10_ = ours ? 0 : bpm10;
    }

    void begin(unsigned freshSession) {
        const unsigned fresh = freshSession & 0x3FFF;
        session_ = fresh == 0 ? 1 : fresh == session_ ? (fresh % 0x3FFF) + 1 : fresh;
        frames_ = 0;
        beatDueAt_ = 0;
        screen_.forget();
        announceOwed_ = true;
    }

    unsigned session_ = 0;
    uint8_t state_ = 0;
    uint8_t frames_ = 0;
    bool announceOwed_ = false;
    int64_t beatDueAt_ = 0;
    int partnerBpm10_ = 0;
    int newBpm10_ = 0;
    std::array<int, 4> temposWeTold_{};
    size_t nextTold_ = 0;
    std::array<uint8_t, 4> faderPlaces_{};
    bool placesAreNew_ = false;
    bool partnerPlays_ = false;
    KeyboardScreen screen_;
    int64_t heardAtMicros_ = 0;
};

}

#endif
