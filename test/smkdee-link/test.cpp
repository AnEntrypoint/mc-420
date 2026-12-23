#include "controller_registry.h"
#include "own_sequencer_guard.h"
#include "ble_midi_outbox.h"
#include "control_names.h"
#include "keyboard_link.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace aloop;

namespace {

int g_failures = 0;
void check(bool ok, const std::string& what) {
    if (ok) return;
    g_failures++;
    std::printf("FAIL %s\n", what.c_str());
}

std::string hex(const uint8_t* bytes, size_t n) {
    std::string text;
    char one[4];
    for (size_t i = 0; i < n; i++) {
        std::snprintf(one, sizeof one, i ? " %02X" : "%02X", bytes[i]);
        text += one;
    }
    return text;
}

std::vector<uint8_t> bytesOf(std::istringstream& in) {
    std::vector<uint8_t> bytes;
    for (std::string word; in >> word;) bytes.push_back((uint8_t)std::stoi(word, nullptr, 16));
    return bytes;
}

void letRun(KeyboardView& v, double beats) {
    if (v.phraseBeats > 0) v.phrasePosition = std::fmod(v.phrasePosition + beats, v.phraseBeats);
    for (auto& loop : v.loops) {
        if (loop.state == KeyboardLoop::Records) loop.position += beats;
        else if (loop.beats > 0.0) loop.position = std::fmod(loop.position + beats, loop.beats);
    }
}

struct Replay {
    static constexpr unsigned kSession = 149;
    static constexpr int64_t kIntervalMicros = 7500;
    static constexpr int64_t kStepMicros = 5000;
    const ControllerProfile& profile = *[] {
        for (const auto& p : kProfiles) if (p.hasItsOwnSynthMode) return &p;
        return (const ControllerProfile*)nullptr;
    }();
    KeyboardLink link;
    OwnSequencerGuard guard{ profile };
    int64_t now = 1000000;
    unsigned sessions = kSession;
    int page = kSmkDeePerform;
    uint8_t shadow[128] = {};
    bool valid[128] = {};
    std::vector<std::string> sent;
    KeyboardView view;

    void hear(const std::vector<uint8_t>& frame) {
        if (!link.receive(frame.data(), frame.size(), now, sessions)) return;
        sessions = kSession + 1;
        if (link.open()) guard.keyboardTells(link.controlsAreOurs());
        else guard.keyboardLeavesForItsSynth();
    }
    void serve() {
        if (link.wentSilent(now)) {
            link.end();
            guard.keyboardStopsTelling();
        }
        link.sendWhatChanged(keyboardColours(page, shadow, valid, false), 4096, [&](const uint8_t* m, size_t n) { sent.push_back(hex(m, n)); });
        if (link.hasScreen()) link.sendScreen(view, now, kIntervalMicros, [&](const uint8_t* m, size_t n) { sent.push_back(hex(m, n)); });
    }
    void pass(int64_t micros) {
        for (int64_t left = micros; left > 0; left -= kStepMicros) {
            now += std::min(left, kStepMicros);
            letRun(view, (double)std::min(left, kStepMicros) * view.bpm / 60e6);
            serve();
        }
    }
    void shows(const std::string& what, std::istringstream& in) {
        int n = 0, a = 0, b = 0;
        double x = 0.0, y = 0.0;
        if (what == "tempo") {
            in >> view.bpm >> n >> view.phraseBeats >> view.phrasePosition;
            view.flags = (uint8_t)n;
        } else if (what == "loop") {
            in >> n >> a >> b >> x >> y;
            view.loops[(size_t)n] = { (KeyboardLoop)a, (uint8_t)b, view.loops[(size_t)n].loudness, x, y };
        } else if (what == "loud") {
            in >> n >> a;
            view.loops[(size_t)n].loudness = (uint8_t)a;
        } else if (what == "value") {
            in >> n >> a;
            view.values[(size_t)n] = (uint8_t)a;
        } else if (what == "name") {
            std::string text;
            in >> n;
            std::getline(in >> std::ws, text);
            view.name(n, text.c_str());
        } else if (what == "hold") {
            in >> n >> a >> view.heldMicros >> view.holdNeedsMicros;
            view.hold = (KeyboardHold)n;
            view.heldLoop = (uint8_t)a;
            view.heldMicros *= 1000;
            view.holdNeedsMicros *= 1000;
        } else if (what == "undo") {
            in >> n >> a;
            view.undo = (KeyboardUndo)n;
            view.undoLoop = (uint8_t)a;
        } else if (what == "save") {
            in >> n;
            view.save = (uint8_t)n;
        }
    }
    bool takes(const std::vector<uint8_t>& m) {
        bool taken = false;
        guard.take({ (uint8_t)(m[0] & 0xF0), (uint8_t)(m[0] & 15), m[1], m[2] }, now, [] {}, [&](const MidiMsg&, int64_t) { taken = true; });
        return taken;
    }
};

void replay(const char* path, bool record, bool wrongExpectation) {
    std::ifstream file(path);
    check(file.good(), "the recording opens");
    Replay r;
    size_t matched = 0;
    int lines = 0;
    for (std::string line; std::getline(file, line);) {
        std::istringstream in(line);
        std::string kind;
        in >> kind;
        if (kind == "d") {
            const std::string expected = line.substr(2);
            if (record) continue;
            check(matched < r.sent.size() && r.sent[matched] == (wrongExpectation && matched == 1 ? "F7" : expected), "sent " + expected + ", got " + (matched < r.sent.size() ? r.sent[matched] : "nothing"));
            matched++;
            lines++;
            continue;
        }
        if (!record && kind.size() == 1 && kind != "#") {
            check(matched == r.sent.size(), "nothing else was sent before: " + line);
            matched = r.sent.size();
        }
        if (record) std::cout << line << "\n";
        if (kind == "u") {
            r.hear(bytesOf(in));
            r.serve();
        } else if (kind == "s") {
            std::string what;
            int a = 0, b = 0;
            in >> what;
            r.shows(what, in);
            if (what == "page" || what == "light") in >> a >> b;
            if (what == "page") r.page = a;
            if (what == "light") {
                r.shadow[a] = (uint8_t)b;
                r.valid[a] = true;
            }
            r.serve();
        } else if (kind == "t") {
            int64_t ms = 0;
            in >> ms;
            r.pass(ms * 1000);
        } else if (kind == "y" || kind == "n") {
            check(r.takes(bytesOf(in)) == (kind == "y"), line);
        } else if (kind == "x") {
            r.link.sayGoodbye([&](const uint8_t* m, size_t n) { r.sent.push_back(hex(m, n)); });
            r.guard.keyboardStopsTelling();
        }
        if (record) for (; matched < r.sent.size(); matched++) std::cout << "d " << r.sent[matched] << "\n";
    }
    if (!record) check(lines > 20 && matched == r.sent.size(), "every message was compared");
}

void aStockKeyboardGetsNothing() {
    Replay r;
    r.shadow[kApcBtnShift] = 1;
    r.valid[kApcBtnShift] = true;
    for (int step = 0; step < 200; step++) {
        r.now += 50000;
        r.takes({ (uint8_t)(step & 1 ? 0x99 : 0xB0), (uint8_t)(20 + step % 16), 64 });
        r.serve();
    }
    r.link.sayGoodbye([&](const uint8_t* m, size_t n) { r.sent.push_back(hex(m, n)); });
    check(r.sent.empty(), "a stock SMK-dee is sent nothing");
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x42, 1, 0, 0, 0, 0xF7 });
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 0, 0, 0, 0, 0xF7 });
    r.serve();
    check(r.sent.empty(), "nor is a keyboard that is no SMK-dee");
}

void aFullRadioLosesNoColour() {
    Replay r;
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 0, 0xF7 });
    const KeyboardColours colours = keyboardColours(r.page, r.shadow, r.valid, false);
    int turns = 0, frames = 0;
    while (!r.link.sendWhatChanged(colours, turns % 3 ? 0 : KeyboardLink::kLargestFrame, [&](const uint8_t* m, size_t n) { check(n <= KeyboardLink::kLargestFrame && m[n - 1] == 0xF7, "a whole frame"); frames++; }) && turns < 100) turns++;
    check(frames == 9, "a crowded radio still gets the greeting and all eight frames, one at a time");
}

void everyFunctionHasAColour() {
    uint8_t shadow[128] = {};
    bool valid[128] = {};
    for (int page = kSmkDeePerform; page < kSmkDeePageEnd; page++) {
        for (const PadColour& c : keyboardColours(page, shadow, valid, false)) check(c.red + c.green + c.blue > 0 && c.red < 64 && c.green < 64 && c.blue < 64, "every pad is lit");
        for (int other = kSmkDeePerform; other < page; other++) check(!(keyboardPageColour(page) == keyboardPageColour(other)), "the SHIFT pad tells the pages apart");
    }
    const uint8_t states[] = { kLedOff, kLedGreen, kLedGreenBlink, kLedRed, kLedRedBlink, kLedYellow, kLedYellowBlink };
    std::fill(std::begin(valid), std::end(valid), true);
    std::vector<PadColour> seen;
    for (const uint8_t state : states) {
        shadow[apcLooper(0)] = state;
        const PadColour c = keyboardColours(1, shadow, valid, false)[8];
        for (const PadColour& before : seen) check(!(before == c), "every loop state has its own colour");
        seen.push_back(c);
    }
}

KeyboardView aBusyView() {
    KeyboardView v;
    v.flags = KeyboardView::kTempoValid;
    v.bpm = 120.0;
    v.phraseBeats = 16;
    for (int n = 0; n < KeyboardView::kLoops; n++) v.loops[(size_t)n] = { KeyboardLoop::Plays, 100, 0, 16.0, 0.0 };
    v.name(0, "REVERB");
    return v;
}

int typeOf(const std::vector<uint8_t>& frame) { return frame[5]; }

struct Screen {
    KeyboardScreen screen;
    KeyboardView view = aBusyView();
    int64_t now = 1000000;
    std::vector<std::vector<uint8_t>> frames;
    void run(int64_t micros, bool ourSide = true) {
        for (int64_t at = 0; at < micros; at += 2500) {
            now += 2500;
            letRun(view, 2500.0 * view.bpm / 60e6);
            screen.serve(view, ourSide, now, Replay::kIntervalMicros, [&](const uint8_t* m, size_t n) { frames.emplace_back(m, m + n); });
        }
    }
    int count(int type) const { return (int)std::count_if(frames.begin(), frames.end(), [type](const auto& f) { return typeOf(f) == type; }); }
};

void aSteadyScreenIsSilent() {
    Screen s;
    s.run(2000000);
    check(s.count(0x11) == KeyboardView::kLoops && s.count(0x10) == 1 && s.count(0x12) == 38 && s.count(0x13) == 2, "at first everything is told once");
    s.frames.clear();
    s.run(600000000);
    check(s.frames.empty(), "ten minutes of playing loops need no message: the keyboard's clock carries them, sent " + std::to_string(s.frames.size()));
    s.view.loops[3].position += 0.05;
    s.run(1000000);
    check(s.frames.size() == 1 && typeOf(s.frames[0]) == 0x11 && s.frames[0][6] == 3, "a loop that is off is set right, alone");
    s.frames.clear();
    s.view.bpm = 126.0;
    s.run(5000000);
    check(s.frames.size() == 1 && typeOf(s.frames[0]) == 0x10, "a new tempo is one message: the loops follow it");
}

void newsComeInOrder() {
    Screen s;
    s.run(2000000);
    s.frames.clear();
    for (auto& loop : s.view.loops) loop.volume = 40;
    s.view.values[9] = 40;
    s.view.name(0, "FLANGER");
    s.view.loops[7].state = KeyboardLoop::Muted;
    s.view.hold = KeyboardHold::ErasesLoop;
    s.view.heldMicros = 250000;
    s.view.holdNeedsMicros = 2000000;
    s.run(1000000);
    check(s.frames.size() == 23 && typeOf(s.frames[0]) == 0x14 && typeOf(s.frames[1]) == 0x11 && s.frames[1][6] == 7 && typeOf(s.frames[2]) == 0x13 && typeOf(s.frames[3]) == 0x12,
        "the hold, then the loop that changed state, the dial, the name, then all volumes: " + std::to_string(s.frames.size()));
    s.frames.clear();
    s.view.heldMicros += 500000;
    s.run(500000);
    check(s.frames.empty(), "a hold that goes on needs no message");
    s.view.values[0] = 9;
    s.view.loops[0].loudness = 5;
    s.view.name(1, "TREMOLO");
    s.run(1000000, false);
    check(s.frames.empty(), "on the SMK's side dials, names and meters wait");
    s.run(1000000);
    check(s.frames.size() == 3, "and catch up on the MC-420's");
}

double airMicros(size_t attributePayload) {
    constexpr size_t kPreambleAddressHeaderMicCrc = 1 + 4 + 2 + 4 + 3, kL2capAndAtt = 4 + kAttWriteHeaderBytes;
    return 8.0 * (double)(kPreambleAddressHeaderMicCrc + (attributePayload ? kL2capAndAtt + attributePayload : 0));
}

void theScreenLeavesTheRadioToTheNotes() {
    constexpr int64_t kInterval = 7500;
    constexpr double kGapMicros = 150.0, kOneRadioSlotPairMicros = 1250.0;
    constexpr int kEvents = 60000000 / kInterval;
    Replay r;
    r.view = aBusyView();
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 5, 0xF7 });
    BleMidiOutbox outbox;
    outbox.reset(247, kInterval);
    int busyEvents = 0, clockPulses = 0, latePulses = 0, colourWaits = 0;
    size_t largest = 0, bytes = 0;
    double longestEvent = 0.0;
    int64_t colourAskedAt = -1;
    for (int event = 0; event < kEvents; event++) {
        r.now += kInterval;
        letRun(r.view, (double)kInterval * r.view.bpm / 60e6);
        if (event % 390 == 0) r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x42, 1, 0, 0, 0, 0xF7 });
        for (int n = 0; n < KeyboardView::kLoops; n++) {
            r.view.loops[(size_t)n].volume = (uint8_t)((event / 2) % 128);
            r.view.loops[(size_t)n].loudness = (uint8_t)((event / 7 + n) & 7);
        }
        r.view.values[(size_t)(event % 8)] = (uint8_t)(event % 127);
        if (event % 400 == 200) {
            r.valid[kApcLiveLedNote] = true;
            r.shadow[kApcLiveLedNote] = (uint8_t)(r.shadow[kApcLiveLedNote] ? kLedOff : kLedGreen);
            colourAskedAt = event;
        }
        bool sentColour = false;
        const auto send = [&](const uint8_t* m, size_t n) {
            sentColour = sentColour || m[5] == 0x02;
            check(outbox.sendInTurn(m, n), "the outbox takes it");
        };
        const bool free = outbox.waiting() == 0;
        bool sentLights = false;
        const bool lightsDone = r.link.sendWhatChanged(keyboardColours(r.page, r.shadow, r.valid, false), free ? 400 : 0, [&](const uint8_t* m, size_t n) { sentLights = true; send(m, n); });
        if (free && lightsDone && !sentLights) r.link.sendScreen(r.view, r.now, kInterval, send);
        if (sentColour && colourAskedAt >= 0) {
            colourWaits = std::max(colourWaits, event - (int)colourAskedAt);
            colourAskedAt = -1;
        }
        size_t written = 0;
        bool wrotePulse = false;
        const bool pulse = event % 3 == 0;
        const uint8_t clock = 0xF8;
        if (pulse) {
            clockPulses++;
            outbox.sendAtOnce(&clock, 1, r.now);
        }
        double air = 0.0;
        outbox.flush(r.now, [&](const uint8_t* p, size_t n) {
            if (n == 3 && p[2] == clock) wrotePulse = true;
            else written += n;
            air += air > 0.0 ? airMicros(n) + 2 * kGapMicros + airMicros(0) : airMicros(n);
            return true;
        });
        latePulses += pulse && !wrotePulse;
        if (written) {
            busyEvents++;
            bytes += written;
        }
        if (!sentLights) {
            largest = std::max(largest, written);
            if (!pulse) longestEvent = std::max(longestEvent, (air > 0.0 ? air : airMicros(0)) + kGapMicros + airMicros(3 + 3 * 5) + kGapMicros);
        }
    }
    std::printf("     7.5 ms link, every fader and meter moving for 60 s: %.0f %% of the events carry the screen, %.0f bytes/s, largest packet %zu bytes, longest event with five notes back %.0f us, a colour waits %d event(s) at most\n",
        100.0 * busyEvents / kEvents, (double)bytes / 60.0, largest, longestEvent, colourWaits);
    check(busyEvents <= kEvents / 2 + 400, "the screen leaves every second event empty");
    check(busyEvents > kEvents / 3, "the load was real");
    check(longestEvent <= kOneRadioSlotPairMicros, "an event with a screen message and five notes back fits 1.25 of the 7.5 ms");
    check(latePulses == 0 && clockPulses > 1000, "no clock pulse waits behind the screen");
    check(colourWaits <= 1, "a colour waits one event at most");
}

void anyKeyboardMaySayHello() {
    const uint8_t hello[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 2, 0, 0, 5, 0xF7 }, open37[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 1, 0, 0, 1, 0xF7 };
    check(KeyboardLink::isHello(hello, sizeof hello) && !KeyboardLink::isHello(open37, sizeof open37), "the hello alone makes a keyboard ours, not its name; SMK37 OPEN keeps its own link");
    Replay r;
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 1, 0xF7 });
    check(!r.link.partnerPlays(), "no tempo was told yet");
    check(!r.link.newFaderPlaces(), "nor where the faders stand");
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x46, 10, 127, 0, 64, 0xF7 });
    const uint8_t* const places = r.link.newFaderPlaces();
    check(places && places[0] == 10 && places[1] == 127 && places[3] == 64 && !r.link.newFaderPlaces(), "it tells where its faders stand, once");
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x43, 0x30, 0x09, 1, 0, 0xF7 });
    check(r.link.partnerPlays() && std::fabs(r.link.partnerBpm() - 120.0) < 1e-9, "its tempo is heard while it plays");
    check(r.takes({ 0x9F, 95, 100 }) && r.takes({ 0x8F, 95, 0 }), "its function buttons work on the MC-420's side");
    check(r.takes({ 0x9F, 95, 100 }), "a button is down");
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x42, 0, 0, 0, 0, 0xF7 });
    check(r.takes({ 0x8F, 95, 0 }) && !r.takes({ 0x9F, 95, 100 }), "its release still counts on the SMK's side, a new press does not");
    r.link.end();
    check(!r.link.partnerPlays(), "a lost link holds no tempo");
}

void theLoopsAreAlwaysInSight() {
    for (const bool ourSide : { true, false }) {
        Screen s;
        s.run(3000000);
        double worstMicros = 0.0;
        for (int round = 0; round < 40; round++) {
            const int loop = round % KeyboardView::kLoops;
            s.view.loops[(size_t)loop].state = s.view.loops[(size_t)loop].state == KeyboardLoop::Plays ? KeyboardLoop::Muted : KeyboardLoop::Plays;
            s.view.loops[(size_t)((loop + 3) % KeyboardView::kLoops)].position += 0.5;
            s.frames.clear();
            const int64_t changedAt = s.now;
            const auto told = [&](int which) { return std::any_of(s.frames.begin(), s.frames.end(), [&](const auto& f) { return typeOf(f) == 0x11 && f[6] == which; }); };
            for (int step = 0; step < 400 && !(told(loop) && told((loop + 3) % KeyboardView::kLoops)); step++) {
                for (int slot = 0; slot < 8; slot++) {
                    s.view.values[(size_t)slot] = (uint8_t)((step + slot + round) % 127);
                    s.view.name(slot, step & 1 ? "LEVEL" : "TAIL");
                }
                s.run(2500, ourSide);
            }
            worstMicros = std::max(worstMicros, (double)(s.now - changedAt));
        }
        check(worstMicros < 60000.0, "a loop's new state and place arrive within 60 ms while every knob turns and holds change, took " + std::to_string(worstMicros));
    }
    Screen s;
    s.run(3000000);
    s.frames.clear();
    s.view.savedPlaces = 0x201;
    s.run(100000);
    check(s.frames.size() == 1 && typeOf(s.frames[0]) == 0x18 && s.frames[0][6] == 1 && s.frames[0][7] == 4, "the places in use are told once");
}

void ourTimeArrivesSteady() {
    double worst = 0.0;
    for (const double bpm : { 61.7, 120.0, 173.25 }) {
        Replay r;
        r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 5, 0xF7 });
        check(!r.link.passesTimeOn(), "a keyboard that doesn't ask for the beat gets none");
        r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 13, 0xF7 });
        check(r.link.passesTimeOn(), "one that passes our time on does");
        std::vector<double> early;
        unsigned random = 12345;
        for (int64_t at = 5000000; at < 65000000; at += 1000) {
            if (at < r.link.beatDueAt()) continue;
            const double beat = (double)at * bpm / 60e6;
            int read[6] = {};
            r.link.sendBeat(beat, bpm, at, [&](const uint8_t* m, size_t n) { check(n == KeyboardLink::kBeatFrame, "the beat's length"); for (int k = 0; k < 6; k++) read[k] = m[6 + k]; });
            const double toldBpm = (read[0] | read[1] << 7 | read[2] << 14) / 1000.0, told = (read[3] | read[4] << 7 | read[5] << 14) / 1024.0;
            random = random * 1103515245u + 12345u;
            const bool resent = (random >> 8) % 10 == 0;
            const double arrives = std::ceil(((double)at + 1.0) / 7500.0) * 7500.0 + (resent ? 7500.0 : 0.0) + 200.0;
            const double late = (std::remainder(arrives * toldBpm / 60e6 - told, 128.0)) * 60e6 / toldBpm;
            early.push_back(late);
            if (early.size() < 16) continue;
            const double kept = *std::min_element(early.end() - 16, early.end());
            worst = std::max(worst, std::fabs(kept));
        }
    }
    std::printf("     our beat after the radio, 7.5 ms link, one packet in ten sent twice: the earliest of sixteen is at most %.2f ms late\n", worst / 1000.0);
    check(worst < 2000.0, "our time arrives within 2 ms");
}

void padNamesAreTheCardsNames() {
    check(padNameOnAScreen(apcPreset(0)) == "A1" && padNameOnAScreen(kApcBtnMicrorepeatFirst + 2) == "1/4" && padNameOnAScreen(kApcBtnShift) == "SHIFT" && padNameOnAScreen(apcLooper(16)) == "L17", "bank B's names");
    for (int page = kSmkDeePerform; page < kSmkDeePageEnd; page++)
        for (int place = 0; place < kSmk37PadCount; place++) {
            const std::string name = padNameOnAScreen(smkDeeBankBAction(page, place));
            check(name != "-" && !name.empty() && name.size() <= KeyboardView::kLongestName, "every pad of bank B has a name that fits");
        }
}

void onlyALoneTapTurnsThePage() {
    LoneTap tap;
    tap.pressed(true, 0);
    check(tap.released(true, 100000), "a tap on SHIFT turns the page");
    tap.pressed(true, 0);
    check(!tap.released(true, 900000), "holding it does not");
    tap.pressed(true, 0);
    tap.pressed(false, 50000);
    check(!tap.released(false, 80000) && !tap.released(true, 100000), "nor does SHIFT with another pad");
}

void controlsComeBackWithoutAJump() {
    ControllerSurface s(*[] { for (const auto& p : kProfiles) if (p.hasItsOwnSynthMode) return &p; return (const ControllerProfile*)nullptr; }());
    MidiMsg out[ControllerSurface::kMaxOut];
    s.map({ kControlChange, 0, 73, 10 }, out);
    s.map({ kControlChange, 0, 20, 30 }, out);
    s.turnPage();
    s.map({ kControlChange, 0, 73, 12 }, out);
    check(s.page() == 2, "a small move of fader 4 keeps the page the pad chose");
    s.controlsMovedElsewhere();
    check(s.map({ kControlChange, 0, 20, 90 }, out) == 0, "a dial that was turned for the SMK does not jump");
    check(s.map({ kControlChange, 0, 20, 92 }, out) == 1 && out[0].d2 == kDialTurnCentre + 2, "and turns on from there");
    s.map({ kControlChange, 0, 73, 120 }, out);
    check(s.page() == 2, "fader 4 coming back is only a place");
    s.map({ kControlChange, 0, 73, 60 }, out);
    s.map({ kControlChange, 0, 73, 10 }, out);
    check(s.page() == 1, "moved across, it picks the page again");
}

}

int main(int argc, char** argv) {
    const std::string option = argc > 2 ? argv[2] : "";
    if (argc < 2) return 2;
    replay(argv[1], option == "--record", option == "--wrong-expectation");
    if (option == "--record") return g_failures ? 1 : 0;
    aStockKeyboardGetsNothing();
    aFullRadioLosesNoColour();
    everyFunctionHasAColour();
    aSteadyScreenIsSilent();
    newsComeInOrder();
    theScreenLeavesTheRadioToTheNotes();
    padNamesAreTheCardsNames();
    anyKeyboardMaySayHello();
    ourTimeArrivesSteady();
    theLoopsAreAlwaysInSight();
    onlyALoneTapTurnsThePage();
    controlsComeBackWithoutAJump();
    std::printf(g_failures ? "%d failed\n" : "ok   SMK-dee pad colours, sides and pick-up\n", g_failures);
    return g_failures ? 1 : 0;
}
