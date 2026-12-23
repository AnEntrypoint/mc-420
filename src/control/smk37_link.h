#ifndef ALOOP_SMK37_LINK_H
#define ALOOP_SMK37_LINK_H

#include "clock_follower.h"
#include "controller_profile.h"
#include "smk37_panel/smk37_panel.h"

#include <algorithm>
#include <climits>
#include <cstdint>
#include <functional>

namespace aloop {

constexpr unsigned kEveryPanelPort = SMK37_PANEL_EVERY_PORT;
constexpr int kPanelDialControls[SMK37_PANEL_DIALS] = { 48, 49, 50, 51, 54, 55, 57, 53 };

struct Smk37LinkHost {
    std::function<void(unsigned port, const uint8_t* midi, size_t n)> message;
    std::function<void(unsigned port, const uint8_t* midi, size_t n, int64_t lateMicros)> clock;
    std::function<void(const MidiMsg&)> press;
    std::function<void(int dial, float value)> dial;
    std::function<void(int loop, float level)> level;
};

class Smk37Link {
public:
    static constexpr int64_t kPhrasePulses = 16 * kClockPulsesPerBeat;
    static constexpr int kPulsesPerSixteenth = kClockPulsesPerBeat / 4;
    static constexpr int64_t kClockIsHeardMicros = 500000;

    Smk37Link(Smk37LinkHost host, unsigned session) : host_(std::move(host)) {
        const smk37_panel_host callbacks{ this, sendMessage, takeControl, takeLevel, takeStart };
        smk37_panel_init(&panel_, &callbacks, session);
    }
    Smk37Link(const Smk37Link&) = delete;
    Smk37Link& operator=(const Smk37Link&) = delete;

    static bool isOurs(const uint8_t* midi, size_t n) { return n >= 5 && midi[0] == 0xF0 && midi[1] == 0x7D && midi[2] == 0x4D && midi[3] == 0x34 && midi[4] == 1; }

    bool open() const { return panel_.connected; }
    unsigned port() const { return panel_.port; }

    void receive(unsigned port, const uint8_t* midi, size_t n, int64_t nowMicros) {
        smk37_panel_receive(&panel_, millis(nowMicros), port, midi, n);
        pollAtMicros_ = nowMicros;
    }

    bool pollDue(int64_t nowMicros) const { return nowMicros >= pollAtMicros_; }

    void poll(int64_t nowMicros, smk37_panel_state& state, size_t room, int64_t roomReturnsMicros) {
        state.sends_clock = open() && nowMicros - lastPulseMicros_ < kClockIsHeardMicros;
        const int64_t timer = (int64_t)smk37_panel_poll(&panel_, millis(nowMicros), &state, (unsigned)std::min<size_t>(room, kMostRoom)) * 1000;
        const bool framesMayWait = timer == 0 || (open() && room == 0);
        pollAtMicros_ = nowMicros + (framesMayWait ? roomReturnsMicros : timer);
    }

    void serveClock(int64_t nowMicros, const ClockTimeline& line, int64_t leadMicros) {
        clockAtMicros_ = INT64_MAX;
        if (!open()) {
            follower_ = ClockFollower();
            startWanted_ = false;
            return;
        }
        if (!line.valid || line.bpm <= 1.0) {
            clockAtMicros_ = nowMicros + kLookAgainMicros;
            return;
        }
        follower_.setLeadMicros(leadMicros);
        int64_t due = follower_.deadline(line, nowMicros);
        if (due <= nowMicros) {
            sendPulse(nowMicros, nowMicros - due);
            due = follower_.deadline(line, nowMicros);
        }
        clockAtMicros_ = std::min(due, nowMicros + kLookAgainMicros);
    }

    int64_t nextWakeMicros() const { return std::min(pollAtMicros_, clockAtMicros_); }

    void portLost(unsigned port) { if (open() && panel_.port == port) close(); }

    void close() {
        smk37_panel_close(&panel_);
        follower_ = ClockFollower();
        startWanted_ = false;
    }

private:
    static constexpr size_t kMostRoom = 400;
    static constexpr int64_t kLookAgainMicros = 20000;

    static uint32_t millis(int64_t micros) { return (uint32_t)(micros / 1000); }
    static int64_t floorMod(int64_t a, int64_t b) { return ((a % b) + b) % b; }

    void sendPulse(int64_t nowMicros, int64_t lateMicros) {
        const int64_t inPhrase = floorMod(follower_.nextPulse(), kPhrasePulses);
        const bool onBar = inPhrase % kBarPulses == 0;
        const bool starts = onBar && startWanted_, moves = onBar && !startWanted_ && follower_.beatJumped();
        const uint8_t sixteenth = (uint8_t)(inPhrase / kPulsesPerSixteenth);
        const uint8_t startsHere[] = { 0xF2, sixteenth, 0, kTransportContinue, 0xF8 };
        const uint8_t movesHere[] = { 0xF2, sixteenth, 0, 0xF8 };
        const uint8_t pulse[] = { 0xF8 };
        if (starts) host_.clock(panel_.port, startsHere, sizeof startsHere, lateMicros);
        else if (moves) host_.clock(panel_.port, movesHere, sizeof movesHere, lateMicros);
        else host_.clock(panel_.port, pulse, sizeof pulse, lateMicros);
        if (starts) startWanted_ = false;
        follower_.sent(starts || moves ? ClockFollower::Send::RestartAndTick : ClockFollower::Send::Tick, nowMicros);
        lastPulseMicros_ = nowMicros;
    }

    static Smk37Link& self(void* context) { return *static_cast<Smk37Link*>(context); }
    static void sendMessage(void* context, unsigned port, const uint8_t* midi, size_t n) { self(context).host_.message(port, midi, n); }
    static void takeLevel(void* context, unsigned loop, unsigned value) { self(context).host_.level((int)loop, (float)value / 127.0f); }
    static void takeStart(void* context, int wanted) { self(context).startWanted_ = wanted != 0; }
    static void takeControl(void* context, enum smk37_panel_control kind, unsigned channel, unsigned number, unsigned value) {
        const Smk37LinkHost& host = self(context).host_;
        const int* dial = std::find(std::begin(kPanelDialControls), std::end(kPanelDialControls), (int)number);
        if (kind == SMK37_PANEL_CC && channel == 0 && dial != std::end(kPanelDialControls)) {
            host.dial((int)(dial - kPanelDialControls), (float)value / 127.0f);
            return;
        }
        const uint8_t type = kind == SMK37_PANEL_CC ? kControlChange : kind == SMK37_PANEL_NOTE_ON ? kNoteOn : kNoteOff;
        host.press(MidiMsg{ type, (uint8_t)channel, (uint8_t)number, (uint8_t)value });
    }

    Smk37LinkHost  host_;
    smk37_panel    panel_{};
    ClockFollower  follower_;
    bool           startWanted_ = false;
    int64_t        pollAtMicros_ = 0;
    int64_t        clockAtMicros_ = INT64_MAX;
    int64_t        lastPulseMicros_ = INT64_MIN / 2;
};

}

#endif
