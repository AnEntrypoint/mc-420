#include "../random-player/instrument.h"

#include "press_times.h"
#include "receiver_transport.h"
#include "volume_effects.h"

#include <cstdio>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>
#include <sys/wait.h>
#include <unistd.h>

namespace {
constexpr int kKnobs[kFxKnobCount] = { 48, 49, 50, 51, 54, 55, 57, 53 };
constexpr int kFirstBeat = 15, kShift = 98, kClear = 91, kFirstLoop = 2, kDub = 67, kBuild = 68, kCloud = 69, kPatternDials = 38, kPlayMode = 30, kBigMoves = 109, kRepeats = 82;
constexpr uint8_t kTurnedTo = 100;
enum class Act { AsMeant, NotAtAll, TheNextDial };

using Facts = std::map<std::string, float>;
struct Heard { Facts held, after; };

struct Stage {
    Instrument m;
    Lv2Host effects;
    LinkBridge link;

    Stage() {
        on_stage::effects = &effects;
        on_stage::keepsATempo = true;
        on_stage::tempo = 120.0;
        m.link = &link;
        m.synth->init(48000.0f, 64);
        waits(200);
    }
    void waits(int milliseconds) { for (const long end = m.block + (long)milliseconds * 48 / kFrames; m.block < end;) m.playBlock(); }
    void down(int note, uint8_t channel = 0) { m.touch({ kNoteOn, channel, (uint8_t)note, 100 }); waits(20); }
    void up(int note, uint8_t channel = 0) { m.touch({ kNoteOff, channel, (uint8_t)note, 0 }); waits(20); }
    void tap(int note, uint8_t channel = 0) { down(note, channel); waits(60); up(note, channel); waits(700); }
    void turns(int cc, uint8_t to) { m.touch({ kControlChange, 0, (uint8_t)cc, to }); waits(20); }
    void unlatches() {
        down(kShift);
        m.touch({ kControlChange, 0, 64, 127 });
        m.touch({ kControlChange, 0, 64, 0 });
        up(kShift);
    }
    void beatsThreeTimes(int note) {
        for (int beat = 0; beat < 3; beat++) {
            down(note);
            up(note);
            waits(360);
        }
    }
    void playsAPattern() {
        down(66);
        down(48, 1);
        waits(300);
        up(48, 1);
        up(66);
        waits(500);
        tap(kPlayMode);
        tap(kPlayMode);
        down(48, 1);
        waits(200);
        up(48, 1);
        waits(500);
    }
    void recordsALoop() {
        tap(kFirstLoop);
        waits(300);
        tap(kFirstLoop);
        waits(1500);
    }

    Facts facts() {
        Facts f;
        const ApcGrid& g = *m.grid;
        m.params->forEach([&](const std::string& name, int slot) { f[name] = m.params->heardBySlot(slot); });
        for (const auto& [name, value] : on_stage::engineCells) f["engine/" + name] = value;
        for (int dial = 0; dial < kFxKnobCount; dial++) f["dial/" + std::to_string(g.dialPage()) + "/" + std::to_string(dial + 1)] = m.grid->dialValue(dial, *m.params, m.sampler.get(), on_stage::effects);
        for (int host = 0; host < kVolumeEffectHosts; host++) for (int e = 0; e < kVolumeEffects; e++) f["effect/" + std::to_string(host) + "/" + std::to_string(e + 1)] = volumeEffects().amount(host, e);
        for (int lp = 0; lp < kLooperCount; lp++) {
            const std::string pad = "loop/" + std::to_string(lp + 1) + "/";
            f[pad + "there"] = g.looperHasContent(lp);
            f[pad + "plays"] = g.looperPlaying(lp);
            f[pad + "records"] = g.looperRecording(lp);
            for (int v = 0; v < kLoopValues; v++) f[pad + kLoopValueNames[v]] = g.loopValue(lp, (LoopValue)v, *m.params);
        }
        f["is/shift"] = g.shiftHeld();
        f["is/live"] = g.liveEngaged();
        f["is/several-keys"] = g.keysMultiMode();
        f["is/station"] = (float)g.activeBank();
        f["is/dial-page"] = (float)g.dialPage();
        f["is/synth-knobs"] = g.synthKnobs();
        f["is/synth-on-the-keys"] = g.synthEngaged();
        f["is/every-beat-counts"] = g.quantAllBeats();
        f["is/shuffle"] = (float)g.shuffleMode();
        f["is/automation"] = g.liveIsAutomated();
        f["is/drum-record"] = g.drumRecordMode();
        f["is/input-1"] = g.inputRecordable(0);
        f["is/input-2"] = g.inputRecordable(1);
        f["is/play-light"] = (float)g.play().modeLight();
        f["is/pattern-light"] = (float)g.play().parametersLight();
        f["is/pattern"] = g.play().hasPattern();
        f["is/undo"] = g.undoAvailable();
        f["is/repeat"] = g.microrepeatDiv();
        f["is/keys-sampled"] = m.sampler->chromaticLoaded();
        f["is/drums-loaded"] = (float)m.sampler->drumLoadedCount();
        f["is/tempo"] = (float)on_stage::tempo;
        f["is/saved"] = (float)on_stage::saves;
        f["is/drum-machine-runs"] = clockReceiversRun();
        for (int note = 0; note < 128; note++) f["light/" + std::to_string(note)] = (float)m.light[(size_t)note];
        return f;
    }
};

std::vector<std::string> wordsOf(const std::string& text, char between) {
    std::vector<std::string> out;
    std::istringstream in(text);
    for (std::string word; std::getline(in, word, between);) out.push_back(word);
    return out;
}

const HoldRow& holdNamed(const std::string& name) {
    for (const HoldRow& row : kHoldTable) if (name == row.name) return row;
    std::fprintf(stderr, "no hold is called %s\n", name.c_str());
    std::exit(2);
}

void opensThePage(Stage& s, int page) {
    switch (page) {
        case 0: s.tap(kBuild); s.tap(kDub); return;
        case 1: s.down(kShift); s.tap(kDub); s.up(kShift); return;
        case 2: s.tap(kBuild); return;
        case 3: s.down(kShift); s.tap(kBuild); s.up(kShift); return;
        case 4: s.tap(kCloud); return;
        case 5: s.down(kShift); s.tap(kCloud); s.up(kShift); return;
        case 6: s.down(kShift); s.tap(kCloud); s.up(kShift); s.down(kShift); return;
        case 7: s.tap(kPatternDials); return;
        case 8: s.tap(kBuild); s.down(kBuild); return;
        case 9: s.tap(kCloud); s.down(kCloud); return;
        case 11: s.down(kDub); return;
        default: s.down(kBigMoves); return;
    }
}
void closesThePage(Stage& s, int page) {
    if (page == 6) s.up(kShift);
    if (page == 8) s.up(kBuild);
    if (page == 9) s.up(kCloud);
    if (page == 10) s.up(kBigMoves);
    if (page == 11) s.up(kDub);
}

int knobOf(int dial, Act act) { return kKnobs[(dial - 1 + (act == Act::TheNextDial ? 1 : 0)) % kFxKnobCount]; }

Heard dialUnderAHold(const HoldRow& row, int dial, Act act) {
    Stage s;
    Heard h;
    if (row.held != Hold::Metronome) s.recordsALoop();
    const int button = row.button == kEveryLoopPad ? kFirstLoop : row.button;
    s.down(button);
    s.waits(300);
    if (act != Act::NotAtAll) s.turns(knobOf(dial, act), kTurnedTo);
    s.waits(300);
    h.held = s.facts();
    s.up(button);
    s.waits(1000);
    h.after = s.facts();
    return h;
}

Heard dialOfAPage(int page, int dial, Act act) {
    Stage s;
    Heard h;
    if (page == 0 && dial == 8) s.tap(64);
    opensThePage(s, page);
    s.waits(300);
    if (act != Act::NotAtAll) {
        const float now = s.m.grid->dialValue((dial - 1 + (act == Act::TheNextDial ? 1 : 0)) % kFxKnobCount, *s.m.params, s.m.sampler.get(), on_stage::effects);
        s.turns(knobOf(dial, act), now > 0.6f ? 20 : kTurnedTo);
    }
    s.waits(300);
    h.held = s.facts();
    closesThePage(s, page);
    s.waits(1000);
    h.after = s.facts();
    return h;
}

struct Press { int note; bool isAPedal = false; std::function<void(Stage&)> before = [](Stage&) {}; };

std::map<std::string, Press> presses() {
    const auto aLoop = [](Stage& s) { s.recordsALoop(); };
    const auto storedAt = [](int note) { return [note](Stage& s) {
        s.unlatches();
        s.recordsALoop();
        s.playsAPattern();
        s.m.touch({ kControlChange, 0, 64, 127 });
        s.tap(note);
        s.m.touch({ kControlChange, 0, 64, 0 });
        s.waits(500);
        s.down(kShift);
        s.tap(kPatternDials);
        s.up(kShift);
        s.waits(1000);
    }; };
    const auto aPattern = [](Stage& s) {
        s.playsAPattern();
    };
    const auto aDrumMachine = [](Stage&) { clockReceiverCount().store(1); };
    std::map<std::string, Press> all{
        { "shift", { kShift } }, { "save", { 93, false, aLoop } }, { "clear", { kClear, false, aLoop } }, { "stop", { 81, false, aLoop } }, { "sustain", { 64, true, [](Stage& s) { s.unlatches(); } } },
        { "tap", { 88, false, [](Stage& s) { s.beatsThreeTimes(88); } } }, { "receivers", { 87, false, aDrumMachine } }, { "half", { 70, false, aLoop } }, { "double", { 71, false, aLoop } },
        { "live", { 64 } }, { "keysRecord", { 65 } }, { "drumRecord", { 66 } }, { "dub", { kDub, false, [](Stage& s) { s.tap(kBuild); } } }, { "build", { kBuild } }, { "cloud", { kCloud } },
        { "quant", { 6 } }, { "gate", { 7 } }, { "input1", { 14 } }, { "input2", { 22 } }, { "playMode", { kPlayMode } }, { "patternDials", { kPatternDials, false, aPattern } },
        { "shuffle0", { 15, false, aLoop } }, { "shuffle1", { 23, false, aLoop } }, { "shuffle2", { 31, false, aLoop } }, { "shuffle3", { 39, false, aLoop } },
    };
    for (int i = 0; i < 5; i++) all["repeat" + std::to_string(i)] = { kRepeats + i, false, aLoop };
    for (int i = 0; i < 10; i++) all["arrange" + std::to_string(i)] = { (i >> 1) * 8 + i % 2, false, storedAt((i >> 1) * 8 + i % 2) };
    return all;
}

Heard presses(const Press& p, bool withShift, Act act) {
    Stage s;
    Heard h;
    p.before(s);
    if (withShift) s.down(kShift);
    s.waits(100);
    const auto press = [&](bool down) {
        if (act == Act::NotAtAll) s.waits(20);
        else if (p.isAPedal) { s.m.touch({ kControlChange, 0, (uint8_t)p.note, (uint8_t)(down ? 127 : 0) }); s.waits(20); }
        else if (down) s.down(p.note);
        else s.up(p.note);
    };
    press(true);
    s.waits(80);
    h.held = s.facts();
    press(false);
    if (withShift) s.up(kShift);
    s.waits(1000);
    h.after = s.facts();
    return h;
}

Heard plays(const std::string& id, Act act) {
    const std::vector<std::string> word = wordsOf(id, '/');
    if (word[0] == "hold") return dialUnderAHold(holdNamed(word[1]), std::stoi(word[2]), act);
    if (word[0] == "dial") return dialOfAPage(std::stoi(word[1]), std::stoi(word[2]), act);
    if (word[0] == "press") {
        const auto all = presses();
        const auto one = all.find(word[1]);
        if (one != all.end()) return presses(one->second, false, act);
    }
    if (word[0] == "shift") {
        const int note = std::stoi(word[1]);
        Press p{ note };
        if (note == kClear) p.before = [](Stage& s) { s.recordsALoop(); s.tap(kClear); };
        if (note == kFirstBeat) p.before = [](Stage& s) { s.down(kShift); s.beatsThreeTimes(kFirstBeat); };
        if (note == kPatternDials) p.before = [](Stage& s) { s.recordsALoop(); s.playsAPattern(); };
        return presses(p, true, act);
    }
    std::fprintf(stderr, "nobody knows how to play %s\n", id.c_str());
    std::exit(2);
}

std::string written(const Facts& f) {
    std::ostringstream out;
    for (const auto& [name, value] : f) out << name << ' ' << value << '\n';
    return out.str();
}
Facts read(const std::string& text) {
    Facts f;
    std::istringstream in(text);
    std::string name;
    for (float value; in >> name >> value;) f[name] = value;
    return f;
}

Heard onAFreshInstrument(const std::string& id, Act act) {
    std::fflush(nullptr);
    int ends[2];
    if (::pipe(ends) != 0) std::exit(2);
    const pid_t child = ::fork();
    if (child == 0) {
        ::close(ends[0]);
        std::freopen("/dev/null", "w", stderr);
        std::freopen("/dev/null", "w", stdout);
        const Heard h = plays(id, act);
        const std::string said = written(h.held) + "after 0\n" + written(h.after);
        for (size_t at = 0; at < said.size();) {
            const ssize_t n = ::write(ends[1], said.data() + at, said.size() - at);
            if (n <= 0) ::_exit(3);
            at += (size_t)n;
        }
        ::_exit(0);
    }
    ::close(ends[1]);
    std::string said;
    char some[65536];
    for (ssize_t n; (n = ::read(ends[0], some, sizeof some)) > 0;) said.append(some, (size_t)n);
    ::close(ends[0]);
    int status = 0;
    ::waitpid(child, &status, 0);
    const size_t middle = said.find("after 0\n");
    if (status != 0 || middle == std::string::npos) { std::printf("FAIL %s broke off with status %d\n", id.c_str(), status); std::exit(1); }
    return { read(said.substr(0, middle)), read(said.substr(middle + 8)) };
}

std::string changesBetween(const Facts& without, const Facts& with) {
    std::string out;
    for (const auto& [name, value] : with) {
        const auto before = without.find(name);
        const float was = before == without.end() ? 0.0f : before->second;
        if (std::fabs(value - was) <= 1e-4f) continue;
        char state[24];
        std::snprintf(state, sizeof state, "=%.4g", (double)value);
        out += (out.empty() ? "" : " ") + name + (name.rfind("is/", 0) == 0 ? state : value > was ? "+" : "-");
    }
    return out.empty() ? "-" : out;
}

std::string changesOf(const std::string& id, Act act) {
    const Heard without = onAFreshInstrument(id, Act::NotAtAll), with = onAFreshInstrument(id, act);
    return changesBetween(without.held, with.held) + "\t" + changesBetween(without.after, with.after);
}

std::vector<std::pair<std::string, std::string>> linesOf(const char* path) {
    std::vector<std::pair<std::string, std::string>> out;
    std::ifstream in(path);
    for (std::string line; std::getline(in, line);) {
        const size_t tab = line.find('\t');
        if (!line.empty()) out.emplace_back(line.substr(0, tab), tab == std::string::npos ? "" : line.substr(tab + 1));
    }
    return out;
}
}

int main(int argc, char** argv) {
    const std::string what = argc > 1 ? argv[1] : "";
    const auto lines = argc > 2 ? linesOf(argv[2]) : linesOf("");
    int wrong = 0;
    if (lines.empty()) { std::printf("FAIL no list of functions\n"); return 2; }
    for (const auto& [id, meant] : lines) {
        if (what == "learn") {
            std::printf("%s\t%s\n", id.c_str(), changesOf(id, Act::AsMeant).c_str());
        } else if (what == "check") {
            const std::string is = changesOf(id, Act::AsMeant);
            const bool ok = is == meant && meant != "-\t-";
            std::printf("%s %s%s%s%s%s\n", ok ? "PASS" : "FAIL", id.c_str(), ok ? "" : ": it changed ", ok ? "" : is.c_str(), ok ? "" : " and should change ", ok ? "" : meant.c_str());
            wrong += !ok;
        } else if (what == "prove") {
            const bool deafIsSeen = changesOf(id, Act::NotAtAll) != meant;
            const bool isADial = id.rfind("hold/", 0) == 0 || id.rfind("dial/", 0) == 0;
            const bool swappedIsSeen = !isADial || changesOf(id, Act::TheNextDial) != meant;
            std::printf("%s planted for %s: %s\n", deafIsSeen && swappedIsSeen ? "PASS" : "FAIL", id.c_str(), !deafIsSeen ? "a dead control is not seen" : !swappedIsSeen ? "the next dial in its place is not seen" : "a dead control and a swapped dial are seen");
            wrong += !(deafIsSeen && swappedIsSeen);
        }
        std::fflush(stdout);
    }
    if (what == "check") {
        const auto params = std::make_unique<Stage>();
        for (const HoldRow& row : kHoldTable)
            for (int dial = 0; dial < kDialsOfAHold; dial++) {
                const std::string id = std::string("hold/") + row.name + "/" + std::to_string(dial + 1);
                const bool listed = std::any_of(lines.begin(), lines.end(), [&](const auto& line) { return line.first == id; });
                if (listed == MomentaryDials::there(row, dial, *params->m.params)) continue;
                std::printf("FAIL %s %s\n", id.c_str(), listed ? "is in the list and has nothing to turn" : "can be turned and is not in the list");
                wrong++;
            }
    }
    std::printf("every function: %zu functions, %d wrong\n", lines.size(), wrong);
    return wrong ? 1 : 0;
}
