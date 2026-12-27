#include "controller_registry.h"
#include "own_sequencer_guard.h"
#include "ble_midi_outbox.h"
#include "keyboard_link.h"
#include "keyboard_map.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <functional>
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
    v.beat += beats;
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
    KeyboardLink link;
    int64_t now = 1000000;
    unsigned sessions = kSession;
    std::vector<std::string> sent;
    KeyboardView view;

    void hear(const std::vector<uint8_t>& frame) {
        if (KeyboardLink::isOurs(frame.data(), frame.size()) && link.receive(frame.data(), frame.size(), now, sessions)) sessions = kSession + 1;
    }
    void serve() {
        if (link.wentSilent(now)) link.end();
        const auto send = [&](const uint8_t* m, size_t n) { sent.push_back(hex(m, n)); };
        link.answered(4096, send);
        if (link.open()) link.sendScreen(view, now, kIntervalMicros, send);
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
            view.beatKnown = (n & KeyboardView::kTempoValid) != 0;
        } else if (what == "beat") {
            in >> view.beat;
        } else if (what == "loop") {
            in >> n >> a >> b >> x >> y;
            KeyboardView::Loop& loop = view.loops[(size_t)n];
            loop.state = (KeyboardLoop)a;
            loop.volume = (uint8_t)b;
            loop.beats = x;
            loop.position = y;
        } else if (what == "holds") {
            in >> n >> a;
            view.loops[(size_t)n].holds = (uint8_t)a;
        } else if (what == "outline") {
            in >> n;
            for (int part = 0; part < kOutlineParts; part++) {
                in >> a;
                view.outlines[(size_t)n].parts[(size_t)part] = (uint8_t)a;
            }
            view.outlines[(size_t)n].isNow(0);
        } else if (what == "limits") {
            in >> a;
            view.limits = a != 0;
        } else if (what == "pending") {
            in >> n >> a >> view.pendingBeats;
            view.pending = (KeyboardPending)n;
            view.pendingLoop = (uint8_t)a;
        } else if (what == "value") {
            in >> n >> a;
            view.values[(size_t)n] = (uint8_t)a;
        } else if (what == "synth") {
            in >> n >> a;
            view.synth[(size_t)n] = (uint8_t)a;
        } else if (what == "missing") {
            in >> view.synthMissing;
        } else if (what == "moves") {
            in >> n >> view.synthWithAMove;
            view.dialsWithAMove = (uint8_t)n;
        } else if (what == "text") {
            in >> view.synthTurnedLast >> view.synthText.data();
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
    static bool takes(const std::vector<uint8_t>& m) {
        MidiMsg out;
        return routeOnTheMap({ (uint8_t)(m[0] & 0xF0), (uint8_t)(m[0] & 15), m[1], m[2] }, out) != MapRoute::Nothing;
    }
    size_t count(const std::string& type) const { return (size_t)std::count_if(sent.begin(), sent.end(), [&](const std::string& s) { return s.compare(15, 2, type) == 0; }); }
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
            in >> what;
            r.shows(what, in);
            r.serve();
        } else if (kind == "t") {
            int64_t ms = 0;
            in >> ms;
            r.pass(ms * 1000);
        } else if (kind == "y" || kind == "n") {
            check(r.takes(bytesOf(in)) == (kind == "y"), line);
        } else if (kind == "x") {
            r.link.sayGoodbye([&](const uint8_t* m, size_t n) { r.sent.push_back(hex(m, n)); });
        }
        if (record) for (; matched < r.sent.size(); matched++) std::cout << "d " << r.sent[matched] << "\n";
    }
    if (!record) check(lines > 20 && matched == r.sent.size(), "every message was compared");
}

void aStockKeyboardGetsNothing() {
    Replay r;
    r.view.bpm = 120.0;
    for (int step = 0; step < 200; step++) {
        r.now += 50000;
        r.serve();
    }
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x42, 1, 0, 0, 0, 0xF7 });
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 1, 0, 0, 0, 0xF7 });
    r.hear({ 0xF0, 0x7D, 0x46, 0x4C, 1, 0x41, 3, 0, 0, 0, 0xF7 });
    r.serve();
    r.link.sayGoodbye([&](const uint8_t* m, size_t n) { r.sent.push_back(hex(m, n)); });
    check(r.sent.empty(), "without its hello a keyboard is sent nothing");
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 0, 0xF7 });
    check(!r.link.answered(KeyboardLink::kAnnounceFrame - 1, [](const uint8_t*, size_t) {}), "a full radio keeps the answer for later");
    check(r.link.answered(KeyboardLink::kAnnounceFrame, [&](const uint8_t* m, size_t n) { r.sent.push_back(hex(m, n)); }) && r.count("01") == 1, "and then says it");
}

KeyboardView aBusyView() {
    KeyboardView v;
    v.flags = KeyboardView::kTempoValid;
    v.beatKnown = true;
    v.beat = 100.0;
    v.bpm = 120.0;
    v.phraseBeats = 16;
    for (int n = 0; n < KeyboardView::kLoops; n++) v.loops[(size_t)n] = { KeyboardLoop::Plays, 100, 0, 16.0, 0.0 };
    v.name(KeyboardView::kDialPageName, "DUB");
    v.name(KeyboardView::kSoundName, "START");
    v.name(KeyboardView::kFamilyName, "LEAD");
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
    check(typeOf(s.frames[0]) == 0x1C && s.count(0x1C) == 1 && s.count(0x11) == KeyboardView::kLoops && s.count(0x10) == 1 && s.count(0x12) == 3 && s.count(0x13) == 1 && s.count(0x19) == 4 && s.count(0x1B) == 1 && s.count(0x21) == 1, "at first everything is told once, the loops' states before the rest");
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

void aLateMessageStillShowsTheRightPlace() {
    const auto two = [](const std::vector<uint8_t>& f, size_t at) { return (double)(f[at] | f[at + 1] << 7) / 64.0; };
    for (const double startsAt : { 3.0, 127.9 }) {
        for (const double lateMillis : { 0.0, 20.0, 150.0, 900.0 }) {
            Screen s;
            s.view.beat = startsAt;
            for (auto& loop : s.view.loops) loop = { KeyboardLoop::Plays, 100, 0, 200.0, 170.0 };
            s.view.pending = KeyboardPending::LoopFinishes;
            s.view.pendingBeats = 8.0;
            const double beatAtFirst = s.view.beat, placeAtFirst = 170.0, phraseAtFirst = s.view.phrasePosition;
            s.run(400000);
            const double late = lateMillis * s.view.bpm / 60e3, arrivesAt = s.view.beat + late, passed = arrivesAt - beatAtFirst;
            const auto since = [&](double when) { return std::fmod(arrivesAt - when + 256.0, 128.0); };
            int loops = 0, others = 0;
            for (const auto& f : s.frames) {
                if (typeOf(f) == 0x11) {
                    check(f.size() == 16 && std::fabs(two(f, 11) + since(two(f, 13)) - (placeAtFirst + passed)) < 0.04, "a loop's place is right however late it comes");
                    loops++;
                } else if (typeOf(f) == 0x10) {
                    check(f.size() == 16 && std::fabs(std::fmod(two(f, 10) + since(two(f, 13)), 16.0) - std::fmod(phraseAtFirst + passed, 16.0)) < 0.04, "and the phrase's");
                    others++;
                } else if (typeOf(f) == 0x1F) {
                    check(f.size() == 13 && two(f, 8) == s.view.pendingBeats && since(two(f, 10)) >= late && since(two(f, 10)) < passed + 0.04, "and when a loop finishes, counted from the beat it was said at");
                    others++;
                }
            }
            check(loops == KeyboardView::kLoops && others == 2, "all of them were looked at");
        }
    }
    Screen alone;
    alone.view.beatKnown = false;
    alone.run(400000);
    for (const auto& f : alone.frames) if (typeOf(f) == 0x11) check(f.size() == 14, "without a shared beat no time is told");
}

void newsComeInOrder() {
    Screen s;
    s.run(2000000);
    s.frames.clear();
    for (auto& loop : s.view.loops) loop.volume = 40;
    s.view.values[9] = 40;
    s.view.name(KeyboardView::kSoundName, "FLANGER");
    s.view.loops[7].state = KeyboardLoop::Muted;
    s.view.loops[7].holds = kHoldsDrums | kHoldsInput;
    s.view.outlines[2].isNow(0);
    s.view.limits = true;
    s.view.hold = KeyboardHold::ErasesLoop;
    s.view.heldMicros = 250000;
    s.view.holdNeedsMicros = 2000000;
    s.run(1000000);
    const std::vector<int> firstOnes{ 0x1C, 0x14 };
    check(typeOf(s.frames[0]) == firstOnes[0] && typeOf(s.frames[1]) == firstOnes[1] && s.count(0x11) == KeyboardView::kLoops && s.count(0x13) == 1 && s.count(0x12) == 1 && s.count(0x1E) == 1 && s.count(0x1D) == 1 && s.count(0x16) == 1 && typeOf(s.frames.back()) == 0x16,
        "states, the hold, then the rest, limiting last");
    s.frames.clear();
    s.view.heldMicros += 500000;
    s.run(500000);
    check(s.frames.empty(), "a hold that goes on needs no message");
    s.view.values[0] = 9;
    s.view.limits = true;
    s.view.name(KeyboardView::kFamilyName, "BASS");
    s.run(1000000, false);
    check(s.frames.empty(), "on the SMK's side dials and names wait");
    s.view.lendsDials = true;
    s.run(1000000, false);
    check(s.count(0x13) == 1 && s.count(0x12) == 1 && s.frames.size() == 2, "unless a hold shows them");
    s.frames.clear();
    s.view.dialsWithAMove = 0x81;
    s.view.synthWithAMove = 1ull << 12;
    s.run(1000000);
    check(s.count(0x22) == 1 && s.frames.size() == 1 && s.frames[0][6] == 1 && s.frames[0][7] == 1 && s.frames[0][9] == 1 << 5, "which dials have a caught move running is told once");
    s.view.dialsWithAMove = 0;
    s.view.synthWithAMove = 0;
    s.run(1000000);
    check(s.frames.size() == 2 && s.frames[1][6] == 0 && s.frames[1][9] == 0, "and once when they stop");
    s.frames.clear();
    s.view.pending = KeyboardPending::LoopFinishes;
    s.view.pendingBeats = 1.5;
    s.run(20000);
    s.view.pendingBeats = 1.0;
    s.run(500000);
    check(s.frames.size() == 1 && typeOf(s.frames[0]) == 0x1F && s.frames[0][6] == 1 && s.frames[0][8] == 96, "what is pending is told once, with its time");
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
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 1, 0xF7 });
    BleMidiOutbox outbox;
    outbox.reset(247, kInterval);
    int busyEvents = 0, echoes = 0, lateEchoes = 0;
    size_t largest = 0, bytes = 0;
    double longestEvent = 0.0;
    for (int event = 0; event < kEvents; event++) {
        r.now += kInterval;
        letRun(r.view, (double)kInterval * r.view.bpm / 60e6);
        if (event % 390 == 0) r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x42, 1, 0, 0, 0, 0xF7 });
        for (auto& loop : r.view.loops) loop.volume = (uint8_t)((event / 2) % 128);
        r.view.limits = event % 400 < 200;
        r.view.values[(size_t)(event % 8)] = (uint8_t)(event % 127);
        const auto send = [&](const uint8_t* m, size_t n) { check(outbox.sendInTurn(m, n), "the outbox takes it"); };
        const bool free = outbox.waiting() == 0;
        if (free && r.link.answered(400, send) && outbox.waiting() == 0) r.link.sendScreen(r.view, r.now, kInterval, send);
        const bool echo = event % 9 == 0;
        const uint8_t note[] = { 0x90, 60, 100 };
        if (echo) {
            echoes++;
            outbox.sendAtOnce(note, sizeof note, r.now);
        }
        size_t written = 0;
        double air = 0.0;
        bool wroteEcho = false;
        outbox.flush(r.now, [&](const uint8_t* p, size_t n) {
            for (size_t k = 0; k + 2 < n; k++) wroteEcho = wroteEcho || std::equal(std::begin(note), std::end(note), p + k);
            if (n != 5) written += n;
            air += air > 0.0 ? airMicros(n) + 2 * kGapMicros + airMicros(0) : airMicros(n);
            return true;
        });
        lateEchoes += echo && !wroteEcho;
        if (!written) continue;
        busyEvents++;
        bytes += written;
        largest = std::max(largest, written);
        if (!echo) longestEvent = std::max(longestEvent, air + kGapMicros + airMicros(3 + 3 * 5) + kGapMicros);
    }
    std::printf("     7.5 ms link, every loop's volume, the dials and the level moving for 60 s: %.0f %% of the events carry the screen, %.0f bytes/s, largest packet %zu bytes, longest event with five notes back %.0f us\n",
        100.0 * busyEvents / kEvents, (double)bytes / 60.0, largest, longestEvent);
    check(busyEvents <= kEvents / 2 + 400 && busyEvents > kEvents / 4, "the screen leaves every second event empty, and the load was real");
    check(longestEvent <= kOneRadioSlotPairMicros, "an event with a screen message and five notes back fits 1.25 of the 7.5 ms");
    check(lateEchoes == 0 && echoes > 500, "no note waits behind the screen");
}

void theKeyboardTellsItsTempoAndPlaces() {
    Replay r;
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 1, 0xF7 });
    check(!r.link.partnerPlays() && !r.link.newFaderPlaces(), "no tempo and no places were told yet");
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x46, 10, 127, 0, 64, 0xF7 });
    const uint8_t* const places = r.link.newFaderPlaces();
    check(places && places[0] == 10 && places[1] == 127 && places[3] == 64 && !r.link.newFaderPlaces(), "it tells where its faders stand, once");
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x43, 0x30, 0x09, 1, 0, 0xF7 });
    check(r.link.partnerPlays() && std::fabs(r.link.partnerBpm() - 120.0) < 1e-9, "its tempo is heard while it plays");
    r.link.end();
    check(!r.link.partnerPlays(), "a lost link holds no tempo");
}

void theKeyboardsTempoIsTakenOnce() {
    Replay r;
    const std::vector<uint8_t> hello{ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 13, 0xF7 };
    const auto says = [&](int bpm10, bool plays) {
        r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x43, (uint8_t)(bpm10 & 127), (uint8_t)(bpm10 >> 7), (uint8_t)plays, 0, 0xF7 });
        return r.link.takeNewTempo();
    };
    const auto weTell = [&](double bpm) { r.link.sendBeat(0.0, bpm, r.now, [](const uint8_t*, size_t) {}); };
    const auto is = [](double taken, double bpm) { return std::fabs(taken - bpm) < 1e-9; };
    r.hear(hello);
    check(is(says(1000, true), 100.0), "a keyboard that starts to play brings its tempo");
    check(is(r.link.takeNewTempo(), 0.0), "once: a tempo turned on our side afterwards stays");
    check(is(says(1000, true), 0.0), "said again, it is no news");
    weTell(97.95);
    weTell(130.0);
    check(is(says(980, true), 0.0) && is(says(1300, true), 0.0), "a tempo of our beat said back is no news");
    check(is(says(900, false), 0.0), "a keyboard that rests brings none");
    check(is(says(900, true), 90.0), "playing again, its own tempo counts");
    check(is(says(1100, true), 110.0), "and so does a tempo it turns");
    r.hear(hello);
    check(is(says(1300, true), 130.0), "a new session hears it afresh");
}

void onlyTheMapsNumbersComeIn() {
    check(Replay::takes({ 0x99, 36, 100 }) && Replay::takes({ 0x99, 51, 100 }) && Replay::takes({ 0x99, 52, 100 }) && Replay::takes({ 0x99, 63, 100 }) && Replay::takes({ 0x99, 64, 100 }) && Replay::takes({ 0x99, 83, 100 }) && !Replay::takes({ 0x99, 84, 100 }) && !Replay::takes({ 0x99, 35, 100 }), "channel 10: sixteen loops, twelve drums and twenty meant loops");
    check(Replay::takes({ 0x9C, 60, 100 }) && Replay::takes({ 0xEC, 0, 70 }) && !Replay::takes({ 0x90, 60, 100 }) && !Replay::takes({ 0x93, 36, 100 }), "channel 13 is the keys, the KO's channels stay out");
    MidiMsg out;
    check(routeOnTheMap({ kNoteOn, kRawFunctionsChannel, kApcBtnStopAllNote, 127 }, out) == MapRoute::Mapped && out.d1 == kApcStopOrPlayNote && out.channel == kApcPadChannel, "stop also brings back");
    check(routeOnTheMap({ kControlChange, kRawFunctionsChannel, 21, 70 }, out) == MapRoute::Mapped && out.d1 == kApcPlayedDialFineFirstCc + 1, "a knob turns its fixed dial");
    check(Replay::takes({ 0xBF, 72, 5 }) && !Replay::takes({ 0xBF, 74, 5 }) && !Replay::takes({ 0xBF, 58, 5 }) && Replay::takes({ 0xBF, 57, 5 }) && Replay::takes({ 0xBF, 89, 5 }), "a number without a job does nothing");
}

struct PlayedLoop {
    LoopOutlines<KeyboardView::kLoops> outlines;
    double beats = 16.0, at = 0.0, pollSeconds = 0.012;
    float volume = 1.0f;
    std::function<float(double)> levelDb = [](double beat) { return std::fmod(beat, 4.0) < 0.25 ? -2.0f : -26.0f; };
    void plays(double howManyBeats) {
        for (double played = 0.0; played < howManyBeats; played += pollSeconds * 2.0) {
            outlines.hears(2, beats, at, levelDb(at) + 20.0f * std::log10(volume), volume);
            at = std::fmod(at + pollSeconds * 2.0, beats);
        }
    }
    const LoopOutline& outline() const { return outlines.of(2); }
};

void theOutlineIsTheLoops() {
    for (const double pollSeconds : { 0.012, 0.05 }) {
        for (const float volume : { 1.0f, 0.3f }) {
            PlayedLoop loop;
            loop.pollSeconds = pollSeconds;
            loop.volume = volume;
            loop.plays(9.0);
            check(loop.outline().groups == 2 && loop.outline().knows(0) && !loop.outline().knows(1), "a long loop's outline comes part by part");
            loop.plays(8.0);
            const auto& parts = loop.outline().parts;
            check(loop.outline().knows(1) && parts[0] == 7 && parts[16] == 7 && parts[32] == 7 && parts[8] == 2 && parts[40] == 2, "its beats stand out, whatever its volume");
        }
    }
    PlayedLoop loop;
    loop.plays(40.0);
    const LoopOutline first = loop.outline();
    loop.volume = 0.2f;
    loop.plays(40.0);
    check(loop.outline().versions == first.versions, "a volume, a round more: the same outline, no message");
    loop.outlines.pauses(2);
    loop.at = 3.0;
    loop.plays(40.0);
    check(loop.outline().versions == first.versions, "muted and back: the same outline");
    loop.beats = 32.0;
    loop.levelDb = [](double beat) { return std::fmod(beat, 8.0) < 0.5 ? -2.0f : -26.0f; };
    loop.at = 0.0;
    loop.plays(80.0);
    check(loop.outline().versions == first.versions && loop.outline().groups == 2, "half speed keeps it: its parts are shares of the loop");
    loop.levelDb = [](double beat) { return std::fmod(beat, 8.0) < 4.0 ? -4.0f : -40.0f; };
    loop.plays(80.0);
    check(loop.outline().versions[0] != first.versions[0] && loop.outline().parts[4] == 6 && loop.outline().parts[12] == 0, "other sound in the same loop is told");
    const uint16_t before = loop.outline().versions[0];
    loop.outlines.forget(2);
    check(!loop.outline().knows(0), "a new take has none yet");
    loop.beats = 4.0;
    loop.at = 0.0;
    loop.plays(9.0);
    check(loop.outline().groups == 1 && loop.outline().knows(0) && loop.outline().versions[0] != before, "and gets its own after one round");
}

void anOutlineComesBackWithItsLoop() {
    Screen s;
    s.view.outlines[2].isNow(0);
    s.run(2000000);
    s.frames.clear();
    const KeyboardLoop was = s.view.loops[2].state;
    s.view.loops[2].state = KeyboardLoop::Empty;
    s.run(500000);
    s.view.loops[2].state = was;
    s.run(500000);
    check(s.count(0x1D) == 1, "undo of an erase tells the outline again at once");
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
            for (int step = 0; step < 400 && !(s.count(0x1C) && told((loop + 3) % KeyboardView::kLoops)); step++) {
                for (int slot = 0; slot < 8; slot++) {
                    s.view.values[(size_t)slot] = (uint8_t)((step + slot + round) % 127);
                    s.view.name(slot % KeyboardView::kNames, step & 1 ? "LEVEL" : "TAIL");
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
    s.frames.clear();
    s.view.gateMode = 3;
    s.view.switches = KeyboardView::kAnyWholeBeat | KeyboardView::kInput2Processed;
    s.run(100000);
    const auto modes = s.frames;
    s.frames.clear();
    s.view.sound = 88;
    s.view.kit = 22;
    s.run(100000);
    check(s.frames.size() == 1 && typeOf(s.frames[0]) == 0x23 && s.frames[0][6] == 88 && s.frames[0][7] == 22, "the chosen sound and kit are told once, by their numbers");
    s.frames.clear();
    s.view.synth[KeyboardView::kSynthParameters] = 99;
    s.view.values[11] = 64;
    s.run(400000);
    check(s.count(0x19) == 1 && s.count(0x13) == 1 && s.frames.size() == 2, "the synth's length and the drums are told once each");
    for (const auto& f : s.frames) check(f.size() == 9 && (typeOf(f) == 0x19 ? f[6] == 45 && f[7] == 99 : f[6] == 11 && f[7] == 64), "with their numbers, alone");
    s.frames = modes;
    check(s.frames.size() == 1 && typeOf(s.frames[0]) == 0x21 && s.frames[0][6] == 3 && s.frames[0][7] == 5, "the gate mode and the switches are told once");
}

struct Traffic {
    static constexpr int64_t kEventMicros = 7500;
    Replay r;
    BleMidiOutbox outbox;
    int frames = 0, packets = 0, events = 0;
    size_t bytes = 0;
    std::vector<std::vector<uint8_t>> heard;

    Traffic() {
        outbox.reset(247, kEventMicros);
        r.view = aBusyView();
        for (auto& loop : r.view.loops) loop = {};
        hello();
    }
    void hello() { r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 1, 0xF7 }); }
    void event() {
        r.now += kEventMicros;
        events++;
        letRun(r.view, (double)kEventMicros * r.view.bpm / 60e6);
        const auto send = [&](const uint8_t* m, size_t n) {
            frames++;
            heard.emplace_back(m, m + n);
            check(outbox.sendInTurn(m, n), "the outbox takes it");
        };
        const bool free = outbox.waiting() == 0;
        if (free && r.link.answered(400, send) && outbox.waiting() == 0) r.link.sendScreen(r.view, r.now, kEventMicros, send);
        outbox.flush(r.now, [&](const uint8_t*, size_t n) {
            packets++;
            bytes += n;
            return true;
        });
    }
    void run(double seconds) { for (int k = (int)(seconds * 1e6 / kEventMicros); k > 0; k--) event(); }
    void countAnew() {
        frames = packets = events = 0;
        bytes = 0;
        heard.clear();
    }
    void loopIs(int loop, KeyboardLoop state) {
        KeyboardView::Loop& l = r.view.loops[(size_t)loop];
        l = { state, 100, l.holds, state == KeyboardLoop::Records ? 0.0 : 16.0, 0.0 };
        if (state == KeyboardLoop::Records) r.view.outlines[(size_t)loop].known = 0;
    }
    double millisUntil(const std::function<bool(const std::vector<uint8_t>&)>& tells) {
        heard.clear();
        for (int k = 1; k < 1000; k++) {
            event();
            if (std::any_of(heard.begin(), heard.end(), tells)) return k * kEventMicros / 1000.0;
        }
        return 1e9;
    }
    void says(const char* what) const { std::printf("       %-34s %5d messages %6zu bytes, %4.1f %% of the radio slots\n", what, frames, bytes, 100.0 * packets / std::max(events, 1)); }
};


struct Budget { const char* what; int frames; size_t bytes; };

void aSessionStaysCheap() {
    std::printf("     the whole session, 7.5 ms link\n");
    Traffic t;
    const auto keep = [&](const Budget& most) {
        t.says(most.what);
        check(t.frames <= most.frames && t.bytes <= most.bytes, std::string(most.what) + " stays within " + std::to_string(most.frames) + " messages and " + std::to_string(most.bytes) + " bytes");
        t.countAnew();
    };
    int last = 0;
    for (int k = 1; k <= 1000; k++) {
        const int before = t.frames;
        t.event();
        if (t.frames != before) last = k;
    }
    std::printf("       connecting is complete after %.0f ms\n", last * Traffic::kEventMicros / 1000.0);
    check(last * Traffic::kEventMicros <= 250000, "connecting takes a quarter of a second at most");
    keep({ "connecting, nothing recorded yet", 15, 262 });
    for (int second = 0; second < 60; second++) {
        const int loop = second / 8 % 16;
        if (second % 8 == 0) t.loopIs(loop, KeyboardLoop::Records);
        if (second % 8 == 7) {
            t.loopIs(loop, KeyboardLoop::Plays);
            t.r.view.loops[(size_t)loop].holds = kHoldsInput;
        }
        if (second % 8 == 5 && loop > 0) t.r.view.outlines[(size_t)loop - 1].isNow(0);
        for (int k = 0; k < 133; k++) {
            if (second % 4 == 1) t.r.view.values[2] = (uint8_t)std::min(127, 20 + k);
            t.event();
        }
    }
    keep({ "a minute of normal playing", 130, 2300 });
    for (int k = 0; k < 8000; k++) {
        for (int slot = 0; slot < 8; slot++) t.r.view.values[(size_t)slot] = (uint8_t)((k + slot * 9) % 128);
        for (int n = 0; n < 8; n++) t.r.view.synth[(size_t)n] = (uint8_t)((k + n * 5) % 128);
        t.r.view.synthTurnedLast = 12;
        std::snprintf(t.r.view.synthText.data(), t.r.view.synthText.size(), "%d Hz", 100 + k);
        t.event();
    }
    keep({ "a minute of every knob turning", 1500, 22000 });
    for (int n = 0; n < 16; n++) t.loopIs(n, KeyboardLoop::Muted);
    t.run(2.0);
    keep({ "16 loops change at once", 21, 400 });
    double lights = 0.0, places = 0.0, dials = 0.0;
    unsigned random = 1;
    for (int round = 0; round < 60; round++) {
        for (int k = 0; k < 9 + round % 7; k++) {
            for (int slot = 0; slot < 8; slot++) t.r.view.values[(size_t)slot] = (uint8_t)((random = random * 1103515245u + 12345u) >> 16 & 127);
            t.event();
        }
        const KeyboardLoop state = round & 1 ? KeyboardLoop::Plays : KeyboardLoop::Records;
        t.loopIs(0, state);
        lights = std::max(lights, t.millisUntil([state](const auto& f) { return typeOf(f) == 0x1C && (f[6] & 7) == (int)state; }));
        t.loopIs(0, state == KeyboardLoop::Plays ? KeyboardLoop::Records : KeyboardLoop::Plays);
        t.run(0.3);
        t.loopIs(0, state);
        places = std::max(places, t.millisUntil([](const auto& f) { return typeOf(f) == 0x11 && f[6] == 0; }));
        t.run(0.4);
        const uint8_t value = t.r.view.values[3] ^= 64;
        dials = std::max(dials, t.millisUntil([value](const auto& f) { return typeOf(f) == 0x13 && f[6] == 3 && f[7] == value; }));
    }
    std::printf("       while other knobs turn, at most: a loop's light %.1f ms, its place on the screen %.1f ms; a dial somebody else moved %.1f ms\n", lights, places, dials);
    check(lights <= 25.0 && places <= 45.0 && dials <= 160.0, "news arrive in time");
    t.countAnew();
    t.r.link.end();
    t.hello();
    for (int k = 0; k < 1000; k++) t.event();
    keep({ "the keyboard comes back, 16 loops", 45, 800 });
    t.run(600.0);
    keep({ "ten quiet minutes", 0, 0 });
}

void aTurnIsToldWhenItEnds() {
    Replay r;
    r.view = aBusyView();
    r.view.synthMissing = 1ull << 21;
    r.view.heldDialsMissing = { 8, 95 };
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 1, 0xF7 });
    r.pass(2000000);
    check(r.sent[1].compare(15, 2, "1C") == 0 && r.count("19") == 4 && r.count("1B") == 1, "the synth comes in three messages around what isn't there, its length in one of its own");
    r.sent.clear();
    for (int k = 0; k < 100; k++) {
        r.view.values[2] = (uint8_t)k;
        r.pass(5000);
    }
    const auto during = r.count("13");
    r.pass(300000);
    check(during <= 2 && r.count("13") <= 3 && r.sent.back() == "F0 7D 4D 34 01 13 02 63 F7", "a turn is told when it ends, a long one four times a second: " + std::to_string(during));
    r.sent.clear();
    for (auto& v : r.view.synth) v = (uint8_t)(v ^ 5);
    r.view.name(KeyboardView::kSoundName, "STAB 2");
    r.pass(75000);
    check(r.count("19") == 4 && r.count("12") == 1, "a new sound is told whole and at once");
    r.sent.clear();
    r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x45, 0, 0, 0, 0, 0xF7 });
    r.pass(2000000);
    check(r.count("01") == 1 && r.count("1C") == 1 && r.count("11") == 20, "asked for a refresh, it tells everything again");
}

void ourTimeArrivesSteady() {
    double worst = 0.0;
    for (const double bpm : { 61.7, 120.0, 173.25 }) {
        Replay r;
        r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 5, 0xF7 });
        check(!r.link.wantsTheBeat(), "a keyboard that doesn't ask for the beat gets none");
        r.hear({ 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 3, 0, 0, 13, 0xF7 });
        check(!r.link.wantsTheBeat(), "one that does, waits for the states");
        r.pass(100000);
        check(r.link.wantsTheBeat() && r.count("1C") == 1, "and then gets it");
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

}

int main(int argc, char** argv) {
    const std::string option = argc > 2 ? argv[2] : "";
    if (argc < 2) return 2;
    replay(argv[1], option == "--record", option == "--wrong-expectation");
    if (option == "--record") return g_failures ? 1 : 0;
    aStockKeyboardGetsNothing();
    aSteadyScreenIsSilent();
    aLateMessageStillShowsTheRightPlace();
    newsComeInOrder();
    theScreenLeavesTheRadioToTheNotes();
    theKeyboardTellsItsTempoAndPlaces();
    theKeyboardsTempoIsTakenOnce();
    onlyTheMapsNumbersComeIn();
    theOutlineIsTheLoops();
    anOutlineComesBackWithItsLoop();
    theLoopsAreAlwaysInSight();
    aTurnIsToldWhenItEnds();
    aSessionStaysCheap();
    ourTimeArrivesSteady();
    std::printf(g_failures ? "%d failed\n" : "ok   the SMK-37's link\n", g_failures);
    return g_failures ? 1 : 0;
}
