#ifndef ALOOP_SMK_DEE_LINK_H
#define ALOOP_SMK_DEE_LINK_H

#include "apc_leds.h"
#include "controller_profile.h"
#include "controller_tables.h"
#include "smk_dee_screen.h"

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

constexpr int kSmkDeePads = 2 * kSmk37PadCount;
using SmkDeeColours = std::array<PadColour, kSmkDeePads>;

constexpr PadColour smkDeePageColour(int page) {
    return page == kSmkDeePerform ? PadColour{ 0, 10, 40 } : page == kSmkDeeArrange ? PadColour{ 0, 34, 24 } : PadColour{ 28, 0, 40 };
}

constexpr PadColour smkDeeRestingColour(uint8_t apcNote, int page, bool isLoop) {
    if (isLoop) return { 3, 3, 5 };
    if (apcNote == kApcBtnShift) return smkDeePageColour(page);
    if (apcNote == kApcBtnClearAllNote) return { 14, 0, 0 };
    const PadColour full = smkDeePageColour(page);
    return { (uint8_t)(full.red / 4), (uint8_t)(full.green / 4), (uint8_t)(full.blue / 4) };
}

constexpr PadColour smkDeeLitColour(uint8_t light) {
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

inline SmkDeeColours smkDeeColours(int page, const uint8_t* shadow, const bool* shadowValid, bool patternRuns) {
    SmkDeeColours colours;
    for (int pad = 0; pad < kSmkDeePads; pad++) {
        const int place = smkDeePlaceFromBottomLeft(pad % kSmk37PadCount);
        const bool inBankA = pad < kSmk37PadCount;
        const uint8_t note = inBankA ? apcLooper(place) : smkDeeBankBAction(page, place);
        const bool isLoop = inBankA || (page == kSmkDeePerform && place < 4);
        const uint8_t light = note == kApcKeyboardPatternNote ? (uint8_t)(patternRuns ? kLedGreen : kLedOff) : shadowValid[note] ? shadow[note] : (uint8_t)kLedOff;
        colours[(size_t)pad] = light == kLedOff ? smkDeeRestingColour(note, page, isLoop) : smkDeeLitColour(light);
    }
    return colours;
}

class SmkDeeLink {
public:
    static constexpr int64_t kSilenceEndsMicros = 3000000;
    static constexpr size_t kPadsInAFrame = 4;
    static constexpr size_t kLargestFrame = 8 + 3 * kPadsInAFrame;

    bool open() const { return session_ != 0; }
    bool controlsAreOurs() const { return open() && (state_ & kControlsOurs); }

    bool hasScreen() const { return open() && hasScreen_; }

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
            return true;
        }
        if (!open()) return false;
        heardAtMicros_ = nowMicros;
        if (type == kMode && (payload[0] & kLeft)) end();
        else if (type == kMode) state_ = payload[0];
        if (type == kRefresh) begin(freshSession);
        return type == kMode || type == kRefresh;
    }

    bool wentSilent(int64_t nowMicros) const { return open() && nowMicros - heardAtMicros_ > kSilenceEndsMicros; }
    void end() { *this = SmkDeeLink(); }

    template <class Send>
    bool sendWhatChanged(const SmkDeeColours& colours, size_t room, Send&& send) {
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
    int64_t sendScreen(const SmkDeeView& view, int64_t nowMicros, int64_t intervalMicros, Send&& send) {
        return screen_.serve(view, controlsAreOurs(), nowMicros, intervalMicros, [&](const uint8_t* midi, size_t n) {
            send(midi, n);
            frames_ = (uint8_t)((frames_ + 1) & 127);
        });
    }

    template <class Send>
    void sayGoodbye(Send&& send) {
        const uint8_t frame[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, kBye, 0xF7 };
        if (open()) send(frame, sizeof frame);
        end();
    }

private:
    enum : uint8_t { kAnnounce = 0x01, kPads = 0x02, kBye = 0x0F, kHello = 0x41, kMode = 0x42, kRefresh = 0x45 };
    enum : uint8_t { kModelPro = 2, kModelElite = 3, kControlsOurs = 1, kLeft = 2, kScreen = 4, kBlink = 64 };
    static constexpr size_t kKeyboardFrame = 11;

    void begin(unsigned freshSession) {
        const unsigned fresh = freshSession & 0x3FFF;
        session_ = fresh == 0 ? 1 : fresh == session_ ? (fresh % 0x3FFF) + 1 : fresh;
        frames_ = 0;
        known_.fill(false);
        screen_.forget();
        announceOwed_ = true;
    }
    bool shows(size_t pad, const SmkDeeColours& colours) const { return known_[pad] && shown_[pad] == colours[pad]; }

    unsigned session_ = 0;
    uint8_t state_ = 0;
    uint8_t frames_ = 0;
    bool announceOwed_ = false;
    bool hasScreen_ = false;
    SmkDeeScreen screen_;
    int64_t heardAtMicros_ = 0;
    SmkDeeColours shown_{};
    std::array<bool, kSmkDeePads> known_{};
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
