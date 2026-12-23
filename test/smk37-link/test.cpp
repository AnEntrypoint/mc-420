#include "../../src/control/ble_midi_outbox.h"
#include "../../src/control/dial_names.h"
#include "../../src/control/smk37_link.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

using namespace aloop;
using Bytes = std::vector<uint8_t>;

static int failures = 0, checks = 0;
static bool wrongExpectation = false;

static void expect(bool ok, const std::string& what) {
    checks++;
    if (ok) return;
    failures++;
    std::printf("FAIL %s\n", what.c_str());
}

struct Reassembled {
    BleMidiPacketReader reader;
    std::vector<Bytes> sysex;
    std::vector<int> clocksAfterSysex;
    void take(const uint8_t* p, size_t n) {
        reader.read(p, n, [&](const BleMidiEvent&) {}, [&](uint16_t, const uint8_t* s, size_t len) { sysex.push_back(Bytes(s, s + len)); });
    }
};

static Bytes numbered(size_t n, uint8_t seed) {
    Bytes m(n);
    for (size_t i = 0; i < n; i++) m[i] = (uint8_t)((seed + i) & 127);
    m.front() = 0xF0;
    m.back() = 0xF7;
    return m;
}

static void outboxKeepsMessagesWhole() {
    for (uint16_t mtu : { 23, 24, 48, 100, 185, 247 }) {
        BleMidiOutbox box;
        box.reset(mtu, 7500);
        Reassembled got;
        std::vector<Bytes> sent;
        std::vector<int64_t> bulkTimes;
        int refusals = 0;
        size_t largest = 0;
        int64_t now = 1000000;
        for (int round = 0; round < 400; round++, now += 1000) {
            if (round < 200 && box.waiting() < 600) {
                const Bytes m = numbered(7 + (size_t)(round * 37 % 122), (uint8_t)round);
                expect(box.sendInTurn(m.data(), m.size()), "a message fits while there is room");
                sent.push_back(m);
            }
            const size_t before = got.sysex.size();
            box.flush(now, [&](const uint8_t* p, size_t n) {
                if (round % 11 == 3) { refusals++; return false; }
                largest = std::max(largest, n);
                got.take(p, n);
                return true;
            });
            if (got.sysex.size() != before) bulkTimes.push_back(now);
        }
        expect(got.sysex == sent, "every message arrives whole and in order at MTU " + std::to_string(mtu));
        expect(largest <= (size_t)mtu - 3, "no packet is larger than the MTU allows");
        expect(refusals > 0 && box.waiting() == 0 && box.nextUs() == INT64_MAX, "refused packets are sent again and an empty outbox sleeps");
        for (size_t i = 1; i < bulkTimes.size(); i++) expect(bulkTimes[i] - bulkTimes[i - 1] >= 1000, "messages are paced");
    }
    BleMidiOutbox box;
    box.reset(23, 7500);
    std::vector<Bytes> packets;
    auto keep = [&](const uint8_t* p, size_t n) { packets.push_back(Bytes(p, p + n)); return true; };
    const Bytes big = numbered(120, 1);
    box.sendInTurn(big.data(), big.size());
    box.sendInTurn(big.data(), big.size());
    box.flush(1000000, keep);
    const size_t first = packets.size();
    const uint8_t clock[] = { 0xF2, 16, 0, 0xFB, 0xF8 };
    box.sendAtOnce(clock, sizeof clock, 1002000);
    box.flush(1002000, keep);
    expect(packets.size() == first + 1 && packets.back().size() == 9 && packets.back()[2] == 0xF2 && packets.back()[6] == 0xFB && packets.back()[8] == 0xF8,
           "a clock pulse does not wait for the messages, and stands between them");
    expect((packets.back()[1] & 0x7F) == (1002 & 0x7F), "a clock pulse carries its own millisecond");
}

struct Desk {
    std::vector<std::string> did;
    std::vector<std::pair<int64_t, Bytes>> clock;
    std::vector<Bytes> messages;
    int64_t now = 5000000;
    smk37_panel_state state{};
    Smk37Link link;

    static std::string line(const char* kind, unsigned a, unsigned b, unsigned c) {
        char text[64];
        std::snprintf(text, sizeof text, "%s %u %u %u", kind, a, b, c);
        return text;
    }
    explicit Desk(unsigned session)
        : link({ [this](unsigned, const uint8_t* m, size_t n) { messages.push_back(Bytes(m, m + n)); },
                 [this](unsigned, const uint8_t* m, size_t n, int64_t late) { expect(late >= 0 && late < 1000, "a pulse knows how late it left"); clock.push_back({ now, Bytes(m, m + n) }); },
                 [this](const MidiMsg& m) { did.push_back(line(m.type == kControlChange ? "cc" : m.type == kNoteOn ? "on" : "off", m.channel, m.d1, m.d2)); },
                 [this](int dial, float v) { did.push_back(line("cc", 0, (unsigned)kPanelDialControls[dial], (unsigned)std::lround(v * 127.0f))); },
                 [this](int loop, float v) { did.push_back("level " + std::to_string(loop) + " " + std::to_string((int)std::lround(v * 127.0f))); } }, session) {
        std::memset(state.levels, 100, sizeof state.levels);
        for (int i = 0; i < SMK37_PANEL_DIALS; i++) state.dials[i] = (uint8_t)(10 * (i + 1));
        state.slope = 64;
        state.bpm10 = 1200;
        state.beats = 16;
        state.flags = SMK37_PANEL_LOOPS_EXIST;
    }
    void hello(unsigned session) {
        const uint8_t m[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, 0x41, 0, (uint8_t)(session & 127), (uint8_t)(session >> 7), 1, 0xF7 };
        link.receive(0, m, sizeof m, now);
    }
    void start(uint8_t wanted) {
        const uint8_t m[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, 0x46, wanted, 0, 0, 0, 0xF7 };
        link.receive(0, m, sizeof m, now);
    }
    void pass(int64_t micros, const ClockTimeline& line, unsigned session, int64_t step = 500) {
        for (const int64_t end = now + micros; now < end; now += step) {
            link.serveClock(now, line, 0);
            if (now >= link.nextWakeMicros() || now % 20000 == 0) link.poll(now, state, 400, 1000);
            if (link.open() && now % 1000000 < step) hello(session);
        }
    }
};

static void recordedConversation(const std::string& path) {
    std::ifstream file(path);
    expect(file.good(), "the recorded conversation opens");
    Desk desk(0x95);
    std::string text;
    size_t heard = 0, expected = 0, fromKeyboard = 0;
    const ClockTimeline none;
    int number = 0;
    while (std::getline(file, text)) {
        number++;
        std::istringstream in(text);
        std::string kind;
        in >> kind;
        if (kind == "u") {
            Bytes m;
            unsigned b;
            while (in >> std::hex >> b) m.push_back((uint8_t)b);
            expect(Smk37Link::isOurs(m.data(), m.size()) && m.size() <= kBleEventBytes, "a keyboard frame is ours and fits one Bluetooth event");
            desk.link.receive(1, m.data(), m.size(), desk.now);
            fromKeyboard++;
        } else if (kind == "h") {
            std::string want;
            std::getline(in >> std::ws, want);
            expected++;
            if (want.rfind("start", 0) == 0) continue;
            for (int waited = 0; heard >= desk.did.size() && waited < 1100; waited += 20) { desk.link.poll(desk.now, desk.state, 400, 1000); desk.now += 20000; }
            if (wrongExpectation && expected == 20) want += "0";
            expect(heard < desk.did.size() && desk.did[heard] == want, "line " + std::to_string(number) + ": wanted " + want + ", got " + (heard < desk.did.size() ? desk.did[heard] : "nothing"));
            heard++;
        } else if (kind == "t") {
            int ms = 0;
            in >> ms;
            for (int gone = 0; gone < ms; gone += 20) { desk.link.poll(desk.now, desk.state, 400, 1000); desk.now += 20000; }
        } else if (kind == "x") {
            desk.link.close();
        } else if (kind == "s") {
            std::string what;
            in >> what;
            unsigned at = 0, value = 0;
            if (what == "light") { in >> at >> value; desk.state.lights[at] = (uint8_t)value; }
            else if (what == "dial") { in >> at >> value; desk.state.dials[at] = (uint8_t)value; }
            else if (what == "level") { in >> at >> value; desk.state.levels[at] = (uint8_t)value; }
            else if (what == "bpm10") { in >> value; desk.state.bpm10 = (uint16_t)value; }
            else if (what == "name") { std::string name; in >> at >> name; std::snprintf(desk.state.dial_names[at], sizeof desk.state.dial_names[at], "%s", name.c_str()); }
            else if (what == "line") { std::string words; std::getline(in >> std::ws, words); std::snprintf(desk.state.line, sizeof desk.state.line, "%s", words.c_str()); }
            else expect(false, "an unknown state line: " + text);
        }
        (void)none;
    }
    expect(expected == 36 && fromKeyboard == 51, "the whole conversation was replayed");
    expect(heard == desk.did.size(), "the keyboard asked for nothing else");
    for (const Bytes& m : desk.messages) expect(m.size() <= BleMidiOutbox::kLongestMessage && m.front() == 0xF0 && m.back() == 0xF7, "every message fits the outbox");
}

static void clockGoesOnlyToAnOpenKeyboard() {
    for (double bpm : { 98.4, 120.0, 174.0 }) {
        Desk desk(300);
        ClockTimeline line{ true, 0.0, desk.now, bpm };
        desk.pass(3000000, line, 300);
        expect(desk.clock.empty(), "no clock before the keyboard answers");
        expect(!desk.messages.empty() && desk.messages.size() <= 4, "only one announcement a second while nobody answers");
        desk.hello(300);
        desk.pass(10000000, line, 300);
        const double want = 10.0 * bpm / 60.0 * 24.0;
        expect(std::fabs((double)desk.clock.size() - want) <= 2.0, "24 pulses a beat");
        for (auto& c : desk.clock) {
            const double pulse = line.pulseAt(c.first);
            expect(std::fabs(pulse - std::round(pulse)) * line.pulseMicros() < 1000.0, "every pulse is on our beat");
            expect(c.second == Bytes{ 0xF8 }, "nothing but clock until PLAY asks");
        }
        for (int phrase = 0; phrase < 5; phrase++) {
            desk.clock.clear();
            desk.start(1);
            desk.pass((int64_t)(60e6 / bpm * 4.5), line, 300);
            int starts = 0;
            for (auto& c : desk.clock) {
                if (c.second.size() == 1) continue;
                starts++;
                const int64_t pulse = (int64_t)std::llround(line.pulseAt(c.first));
                expect(pulse % 96 == 0, "PLAY starts on a bar");
                expect(c.second == Bytes({ 0xF2, (uint8_t)(pulse % 384 / 6), 0, 0xFB, 0xF8 }), "PLAY starts at its place in the phrase");
            }
            expect(starts == 1, "one start for one PLAY");
        }
        desk.clock.clear();
        line.beat = line.pulseAt(desk.now) / 24.0 + 5.37;
        line.atMicros = desk.now;
        desk.pass((int64_t)(60e6 / bpm * 12.0), line, 300);
        int moved = 0;
        for (auto& c : desk.clock) {
            if (c.second.size() == 1) continue;
            moved++;
            const int64_t pulse = (int64_t)std::llround(line.pulseAt(c.first));
            expect(pulse % 96 == 0 && c.second == Bytes({ 0xF2, (uint8_t)(pulse % 384 / 6), 0, 0xF8 }), "after a jump of our beat the next bar carries the place alone, never a start");
        }
        expect(moved == 1, "one place for one jump");
        desk.clock.clear();
        desk.start(1);
        desk.start(0);
        desk.pass(6000000, line, 300);
        for (auto& c : desk.clock) expect(c.second.size() == 1, "a cancelled PLAY starts nothing");
        desk.start(1);
        desk.link.portLost(7);
        expect(desk.link.open(), "another port going away changes nothing");
        desk.link.portLost(0);
        expect(!desk.link.open() && desk.messages.back()[5] == 0x0F, "its port going away ends the session at once");
        desk.clock.clear();
        desk.pass(3000000, line, 300);
        expect(desk.clock.empty(), "and its clock");
    }
}

static void silenceEndsTheSession() {
    Desk desk(1);
    const ClockTimeline line{ true, 0.0, desk.now, 120.0 };
    desk.hello(1);
    const uint8_t pressed[] = { 0xF0, 0x7D, 0x4D, 0x34, 1, 0x43, 0, 1, 0, 90, 0xF7 };
    desk.link.receive(0, pressed, sizeof pressed, desk.now);
    expect(!desk.did.empty() && desk.did.back() == "on 1 48 90", "a key plays");
    for (const int64_t end = desk.now + 3100000; desk.now < end; desk.now += 1000) { desk.link.serveClock(desk.now, line, 0); if (desk.now >= desk.link.nextWakeMicros()) desk.link.poll(desk.now, desk.state, 400, 1000); }
    expect(!desk.link.open(), "three seconds of silence end the session");
    expect(std::find(desk.did.begin(), desk.did.end(), "off 1 48 0") != desk.did.end(), "and release what was held");
}

static void waitingFramesAreFetchedSoon() {
    Desk desk(9);
    desk.hello(9);
    desk.link.poll(desk.now, desk.state, 0, 7500);
    expect(desk.link.nextWakeMicros() <= desk.now + 7500, "with no room it asks again when room can be back");
    size_t rounds = 0;
    while (desk.link.nextWakeMicros() <= desk.now + 7500 && rounds < 100) { desk.now += 7500; desk.link.poll(desk.now, desk.state, 400, 7500); rounds++; }
    expect(rounds > 2 && rounds < 20, "the first page is sent in a few turns, then it sleeps");
}

static void namesFit() {
    for (int page = 0; page < kDialNamePages; page++) for (int dial = 0; dial < kDialsNamed; dial++) for (bool plays : { false, true }) {
        const size_t n = std::strlen(dialName(page, dial, plays));
        expect(n > 0 && n <= 9, "a dial name fits the keyboard's screen");
    }
}

int main(int argc, char** argv) {
    for (int i = 2; i < argc; i++) if (!std::strcmp(argv[i], "--wrong-expectation")) wrongExpectation = true;
    outboxKeepsMessagesWhole();
    recordedConversation(argc > 1 ? argv[1] : "test/smk37-link/messages.txt");
    clockGoesOnlyToAnOpenKeyboard();
    silenceEndsTheSession();
    waitingFramesAreFetchedSoon();
    namesFit();
    std::printf("smk37-link: %d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
