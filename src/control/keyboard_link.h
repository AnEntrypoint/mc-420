#ifndef ALOOP_KEYBOARD_LINK_H
#define ALOOP_KEYBOARD_LINK_H

#include "apc_leds.h"
#include "controller_profile.h"
#include "controller_tables.h"
#include "keyboard_screen.h"

#include <array>
#include <climits>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aloop {

struct PadColour {
    uint8_t red = 0, green = 0, blue = 0;
    bool blinks = false;
    bool operator==(const PadColour& o) const { return red == o.red && green == o.green && blue == o.blue && blinks == o.blinks; }
};

constexpr int kKeyboardPads = 2 * kSmk37PadCount;
using KeyboardColours = std::array<PadColour, kKeyboardPads>;

constexpr PadColour keyboardPageColour(int page) {
    return page == kSmkDeePerform ? PadColour{ 0, 10, 40 } : page == kSmkDeeArrange ? PadColour{ 0, 34, 24 } : PadColour{ 28, 0, 40 };
}

constexpr PadColour keyboardRestingColour(uint8_t apcNote, int page, bool isLoop) {
    if (isLoop) return { 3, 3, 5 };
    if (apcNote == kApcBtnShift) return keyboardPageColour(page);
    if (apcNote == kApcBtnClearAllNote) return { 14, 0, 0 };
    const PadColour full = keyboardPageColour(page);
    return { (uint8_t)(full.red / 4), (uint8_t)(full.green / 4), (uint8_t)(full.blue / 4) };
}

constexpr PadColour keyboardLitColour(uint8_t light) {
    switch (light) {
        case kLedGreen: return { 0, 63, 0 };
        case kLedGreenBlink: return { 0, 63, 0, true };
        case kLedRed: return { 63, 0, 0 };
        case kLedRedBlink: return { 63, 0, 0, true };
        case kLedYellow: return { 63, 34, 0 };
        case kLedYellowBlink: return { 63, 34, 0, true };
        default: return { 50, 50, 50 };
    }
}

inline KeyboardColours keyboardColours(int page, const uint8_t* shadow, const bool* shadowValid, bool patternRuns) {
    KeyboardColours colours;
    for (int pad = 0; pad < kKeyboardPads; pad++) {
        const int place = smkDeePlaceFromBottomLeft(pad % kSmk37PadCount);
        const bool inBankA = pad < kSmk37PadCount;
        const uint8_t note = inBankA ? apcLooper(place) : smkDeeBankBAction(page, place);
        const bool isLoop = inBankA || (page == kSmkDeePerform && place < 4);
        const uint8_t light = note == kApcKeyboardPatternNote ? (uint8_t)(patternRuns ? kLedGreen : kLedOff) : shadowValid[note] ? shadow[note] : (uint8_t)kLedOff;
        colours[(size_t)pad] = light == kLedOff ? keyboardRestingColour(note, page, isLoop) : keyboardLitColour(light);
    }
    return colours;
}

class KeyboardLink {
public:
    static constexpr int64_t kSilenceEndsMicros = 3000000;
    static constexpr size_t kPadsInAFrame = 4;
    static constexpr size_t kLargestFrame = 8 + 3 * kPadsInAFrame;
    static constexpr int64_t kBeatEveryMicros = 503000;
    static constexpr long kBeatsNamed = 128;
    static constexpr long kBeatParts = 1024;
    static constexpr size_t kBeatFrame = 13;

    bool open() const { return session_ != 0; }
    bool controlsAreOurs() const { return open() && (state_ & kControlsOurs); }

    bool hasScreen() const { return open() && hasScreen_; }

    static bool isHello(const uint8_t* midi, size_t n) { return n == kKeyboardFrame && midi[5] == kHello && (midi[6] == kModelPro || midi[6] == kModelElite) && !(midi[9] & kLeft); }
    double partnerBpm() const { return open() ? partnerBpm10_ / 10.0 : 0.0; }
    const uint8_t* newFaderPlaces() {
        const bool areNew = placesAreNew_;
        placesAreNew_ = false;
        return areNew ? faderPlaces_.data() : nullptr;
    }
    bool partnerPlays() const { return open() && partnerPlays_ && partnerBpm10_ > 0; }

    bool receive(const uint8_t* midi, size_t n, int64_t nowMicros, unsigned freshSession) {
        if (n != kKeyboardFrame || midi[n - 1] != 0xF7) return false;
        const uint8_t type = midi[5], *payload = midi + 6;
        if (type == kHello) {
            if ((payload[0] != kModelPro && payload[0] != kModelElite) || (payload[3] & kLeft)) return false;
            const unsigned theirs = payload[1] | (unsigned)payload[2] << 7;
            if (!open() || theirs != session_) begin(freshSession);
            heardAtMicros_ = nowMicros;
            announceOwed_ = true;
            state_ = payload[3] & kControlsOurs;
            hasScreen_ = payload[3] & kScreen;
            passesTimeOn_ = payload[3] & kPassesTimeOn;
            return true;
        }
        if (!open()) return false;
        heardAtMicros_ = nowMicros;
        if (type == kMode && (payload[0] & kLeft)) end();
        else if (type == kMode) state_ = payload[0];
        if (type == kRefresh) begin(freshSession);
        if (type == kTempo) {
            partnerBpm10_ = payload[0] | payload[1] << 7;
            partnerPlays_ = payload[2] & 1;
        }
        if (type == kPlaces) {
            std::copy_n(payload, faderPlaces_.size(), faderPlaces_.begin());
            placesAreNew_ = true;
        }
        return type == kMode || type == kRefresh || type == kPlaces;
    }

    bool wentSilent(int64_t nowMicros) const { return open() && nowMicros - heardAtMicros_ > kSilenceEndsMicros; }
    void end() { *this = KeyboardLink(); }

    template <class Send>
    bool sendWhatChanged(const KeyboardColours& colours, size_t room, Send&& send) {
        if (!open()) return true;
        if (announceOwed_) {
            const uint8_t frame[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, kAnnounce, 0, (uint8_t)(session_ & 127), (uint8_t)(session_ >> 7), frames_, 0, 0xF7 };
            if (room < sizeof frame) return false;
            send(frame, sizeof frame);
            room -= sizeof frame;
            announceOwed_ = false;
        }
        for (size_t pad = 0; pad < colours.size();) {
            if (shows(pad, colours)) { pad++; continue; }
            if (room < kLargestFrame) return false;
            uint8_t frame[kLargestFrame] = { 0xF0, 0x7D, 0x4D, 0x34, 1, kPads, (uint8_t)pad };
            size_t used = 7;
            for (size_t k = 0; k < kPadsInAFrame && pad < colours.size() && !shows(pad, colours); k++, pad++) {
                const PadColour& c = colours[pad];
                frame[used++] = (uint8_t)(c.red | (c.blinks ? kBlink : 0));
                frame[used++] = c.green;
                frame[used++] = c.blue;
                shown_[pad] = c;
                known_[pad] = true;
            }
            frame[used++] = 0xF7;
            send(frame, used);
            room -= used;
            frames_ = (uint8_t)((frames_ + 1) & 127);
        }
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

    bool passesTimeOn() const { return open() && passesTimeOn_; }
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
        beatDueAt_ = nowMicros + kBeatEveryMicros;
    }

    template <class Send>
    void sayGoodbye(Send&& send) {
        const uint8_t frame[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, kBye, 0xF7 };
        if (open()) send(frame, sizeof frame);
        end();
    }

private:
    enum : uint8_t { kAnnounce = 0x01, kPads = 0x02, kBeat = 0x17, kBye = 0x0F, kHello = 0x41, kMode = 0x42, kTempo = 0x43, kRefresh = 0x45, kPlaces = 0x46 };
    enum : uint8_t { kModelPro = 2, kModelElite = 3, kControlsOurs = 1, kLeft = 2, kScreen = 4, kPassesTimeOn = 8, kBlink = 64 };
    static constexpr size_t kKeyboardFrame = 11;

    void begin(unsigned freshSession) {
        const unsigned fresh = freshSession & 0x3FFF;
        session_ = fresh == 0 ? 1 : fresh == session_ ? (fresh % 0x3FFF) + 1 : fresh;
        frames_ = 0;
        beatDueAt_ = 0;
        known_.fill(false);
        screen_.forget();
        announceOwed_ = true;
    }
    bool shows(size_t pad, const KeyboardColours& colours) const { return known_[pad] && shown_[pad] == colours[pad]; }

    unsigned session_ = 0;
    uint8_t state_ = 0;
    uint8_t frames_ = 0;
    bool announceOwed_ = false;
    bool hasScreen_ = false;
    bool passesTimeOn_ = false;
    int64_t beatDueAt_ = 0;
    int partnerBpm10_ = 0;
    std::array<uint8_t, 4> faderPlaces_{};
    bool placesAreNew_ = false;
    bool partnerPlays_ = false;
    KeyboardScreen screen_;
    int64_t heardAtMicros_ = 0;
    KeyboardColours shown_{};
    std::array<bool, kKeyboardPads> known_{};
};

class LoneTap {
public:
    static constexpr int64_t kLongestMicros = 350000;
    void pressed(bool theButton, int64_t atMicros) {
        waiting_ = theButton;
        atMicros_ = atMicros;
    }
    bool released(bool theButton, int64_t atMicros) {
        if (!theButton) return false;
        const bool lone = waiting_ && atMicros - atMicros_ <= kLongestMicros;
        waiting_ = false;
        return lone;
    }
    void forget() { waiting_ = false; }

private:
    bool waiting_ = false;
    int64_t atMicros_ = 0;
};

}

#endif
