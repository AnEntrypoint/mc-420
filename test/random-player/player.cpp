#include "instrument.h"
#include "judge.h"
#include "musician.h"

#include <cctype>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <dirent.h>
#include <execinfo.h>
#include <functional>
#include <set>
#include <sys/wait.h>
#include <unistd.h>
#include <utility>

namespace {
constexpr int64_t kListensOnMicros = 3000000;
#ifdef __SANITIZE_ADDRESS__
unsigned runMayTakeSeconds = 1200;
#else
unsigned runMayTakeSeconds = 240;
#endif
volatile long long soundReachedMicros = 0;
volatile long long messagesPlayed = 0;

void sayWhereItStood(int) {
    char line[96];
    const int length = std::snprintf(line, sizeof line, "a run hung at %lld us of sound after %lld messages:\n", soundReachedMicros, messagesPlayed);
    [[maybe_unused]] const ssize_t told = ::write(STDOUT_FILENO, line, (size_t)length);
    void* frames[48];
    ::backtrace_symbols_fd(frames, ::backtrace(frames, 48), STDOUT_FILENO);
    std::signal(SIGALRM, SIG_DFL);
    std::raise(SIGALRM);
}

enum class Fault { None, Crash, Hang, NotTheSame, BrokenSound, LoopSlips, LoopGrows, LoopRewritten, EngineForgets, LostRelease, LightStays, UndoForgets, DeafPad, SavesUnasked, TakeRunsOn };
constexpr std::pair<Fault, Rule> kPlanted[] = {
    { Fault::Crash, Rule::Crash }, { Fault::Hang, Rule::Hang }, { Fault::NotTheSame, Rule::SameAgain }, { Fault::BrokenSound, Rule::FiniteSound }, { Fault::LoopSlips, Rule::KeepsItsPlace },
    { Fault::LoopGrows, Rule::KeepsItsLength }, { Fault::LoopRewritten, Rule::KeepsItsSound }, { Fault::EngineForgets, Rule::GridIsTheEngine }, { Fault::LostRelease, Rule::NothingHangs },
    { Fault::LightStays, Rule::LightsAreTrue }, { Fault::UndoForgets, Rule::ClearAndBack }, { Fault::DeafPad, Rule::EveryPressAnswers }, { Fault::SavesUnasked, Rule::WritesOnlyWhenAsked },
    { Fault::TakeRunsOn, Rule::TakeEnds },
};

void changeTheLoop(Instrument& m, const std::function<void(LoopEngine::StoredTake&, double&)>& change) {
    for (int lp = 0; lp < kLooperCount; lp++) {
        if (m.engine->takeState(lp) != LoopEngine::TakeState::Settled || !m.engine->holdsTake(lp)) continue;
        LoopEngine::Looper* const looper = reinterpret_cast<LoopEngine::Looper*>(m.zone(lp, "rec"));
        LoopEngine::StoredTake seen;
        seen.wlen = looper->wlen;
        double place = looper->rpos;
        seen.track.reserve(&samplePool(), LoopEngine::kMaxLen);
        change(seen, place);
        looper->rpos = place;
        if (seen.wlen != looper->wlen) { looper->wlen = seen.wlen; looper->wrapLen = (float)seen.wlen; }
        if (!seen.track.empty()) looper->track.write(97, looper->track.read(97) + 0.1f);
        return;
    }
}

void plant(Fault fault, Instrument& m, bool& done) {
    const double seconds = (double)(m.micros() - kPowerOnMicros) / 1e6;
    if (done || seconds < 3.2) return;
    done = fault != Fault::LightStays && fault != Fault::EngineForgets;
    if (fault == Fault::Crash) std::abort();
    if (fault == Fault::Hang) for (volatile bool forever = true; forever;) {}
    if (fault == Fault::NotTheSame) m.out[0] += (float)(::getpid() % 1000) * 1e-4f + 1e-4f;
    if (fault == Fault::BrokenSound) m.out[3] = NAN;
    if (fault == Fault::LoopSlips) changeTheLoop(m, [](auto&, double& place) { place += 1.0; });
    if (fault == Fault::LoopGrows) changeTheLoop(m, [](auto& take, double&) { take.wlen += 1.0; });
    if (fault == Fault::LoopRewritten) changeTheLoop(m, [](auto& take, double&) { take.track.write(0, 1.0f); });
    if (fault == Fault::EngineForgets) for (int lp = 0; lp < kLooperCount; lp++) if (m.engine->takeState(lp) == LoopEngine::TakeState::Settled) { pushLooperCommand(LooperCommand::Kind::Erase, lp); done = true; break; }
    if (fault == Fault::LightStays) m.light[(size_t)kApcLooperNote(0)] = kLedYellow;
    if (fault == Fault::SavesUnasked) on_stage::saves++;
    if (fault == Fault::TakeRunsOn) m.gridSleeps = true;
}

bool reaches(Fault fault, const Touch& t) {
    if (fault == Fault::LostRelease && lifts(t.message) && t.message.d1 == kApcBtnHalfSpeed) return false;
    if (fault == Fault::DeafPad && t.atMicros > 3200000 && heardAs(t.message).channel == kApcPadChannel && t.message.d1 == kApcLooperNote(0)) return false;
    return true;
}

Verdict performed(const Session& session, Fault fault) {
    Instrument m;
    Judge judge(m);
    size_t next = 0;
    bool done = false;
    const int64_t ends = (session.empty() ? 0 : session.back().atMicros) + kListensOnMicros;
    while (m.micros() - kPowerOnMicros < ends && !judge.found()) {
        for (; next < session.size() && session[next].atMicros <= m.micros() - kPowerOnMicros; next++) {
            judge.beforeTouch(session[next].message);
            const bool undo = fault == Fault::UndoForgets && session[next].message.d1 == kApcBtnPlay && lands(session[next].message) && m.grid->shiftHeld();
            if (reaches(fault, session[next])) m.touch(session[next].message);
            if (undo) m.params->setByName("fx/lp", 0.123f);
            judge.afterTouch();
        }
        m.playBlock();
        soundReachedMicros = m.micros() - kPowerOnMicros;
        messagesPlayed = (long long)next;
        plant(fault, m, done);
        judge.afterBlock();
    }
    Verdict verdict = judge.found().value_or(Verdict{});
    verdict.sum = judge.sum();
    verdict.loopsMade = judge.loopsMade();
    return verdict;
}

Verdict apart(const Session& session, Fault fault) {
    std::fflush(stdout);
    int ends[2];
    if (::pipe(ends) != 0) std::abort();
    const pid_t child = ::fork();
    if (child == 0) {
        ::close(ends[0]);
        std::signal(SIGALRM, sayWhereItStood);
        ::alarm(runMayTakeSeconds);
        if (!std::getenv("SHOW_WHAT_ALOOP_SAYS") && !std::freopen("/dev/null", "w", stderr)) std::_Exit(3);
        const Verdict v = performed(session, fault);
        const std::string said = std::to_string((int)v.rule) + ' ' + std::to_string(v.atMicros) + ' ' + std::to_string(v.sum) + ' ' + std::to_string(v.loopsMade) + ' ' + v.what;
        const ssize_t told = ::write(ends[1], said.data(), said.size());
        std::_Exit(told == (ssize_t)said.size() ? 0 : 3);
    }
    ::close(ends[1]);
    std::string said;
    char part[512];
    for (ssize_t n; (n = ::read(ends[0], part, sizeof part)) > 0;) said.append(part, (size_t)n);
    ::close(ends[0]);
    int status = 0;
    ::waitpid(child, &status, 0);
    Verdict v;
    if (WIFSIGNALED(status) && WTERMSIG(status) == SIGALRM) { v.rule = Rule::Hang; v.what = "it did not come to an end"; return v; }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) { v.rule = Rule::Crash; v.what = "it broke off with status " + std::to_string(status); return v; }
    std::istringstream words(said);
    int rule = 0;
    words >> rule >> v.atMicros >> v.sum >> v.loopsMade;
    words.ignore();
    std::getline(words, v.what);
    v.rule = (Rule)rule;
    return v;
}

Verdict judged(const Session& session, Fault fault = Fault::None) {
    const Verdict first = apart(session, fault);
    if (first.rule != Rule::None) return first;
    const Verdict again = apart(session, fault);
    if (again.sum == first.sum) return first;
    return { Rule::SameAgain, 0, "the same presses gave another sound", 0, 0 };
}

std::string kindOf(const std::string& what) {
    std::string kind;
    for (const char c : what) if (!std::isdigit((unsigned char)c) && c != '.') kind += c;
    return kind;
}

Session withoutLooseEnds(const Session& s) {
    Session whole;
    std::set<int> down;
    for (const Touch& t : s) {
        if (lands(t.message)) down.insert(fingerOf(t.message));
        if (lifts(t.message) && !down.erase(fingerOf(t.message))) continue;
        whole.push_back(t);
    }
    int64_t at = whole.empty() ? 0 : whole.back().atMicros;
    for (const int finger : down) whole.push_back({ at += 10000, { kNoteOff, (uint8_t)(finger >> 7), (uint8_t)(finger & 127), 0 } });
    return whole;
}

Session shortest(Session s, Rule rule, Fault fault, int seconds) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(seconds);
    const auto timeLeft = [&] { return std::chrono::steady_clock::now() < until; };
    const Verdict whole = judged(s, fault);
    const auto stillWrong = [&](const Session& less) {
        const Verdict v = judged(less, fault);
        return v.rule == rule && kindOf(v.what) == kindOf(whole.what);
    };
    Session upToThere;
    for (const Touch& t : s) if (t.atMicros <= whole.atMicros) upToThere.push_back(t);
    upToThere = withoutLooseEnds(upToThere);
    if (whole.atMicros > 0 && stillWrong(upToThere)) s = upToThere;
    for (size_t part = std::max<size_t>(1, s.size() / 2); timeLeft();) {
        bool shrank = false;
        for (size_t from = 0; from < s.size() && timeLeft();) {
            Session less = s;
            less.erase(less.begin() + (long)from, less.begin() + (long)std::min(s.size(), from + part));
            less = withoutLooseEnds(less);
            if (less.size() < s.size() && stillWrong(less)) { s = less; shrank = true; }
            else from += part;
        }
        if (part == 1 && !shrank) break;
        part = std::max<size_t>(1, part / 2);
    }
    for (const int64_t pause : { 2000000, 500000, 100000, 20000 })
        for (size_t i = 1; i < s.size() && timeLeft(); i++) {
            const int64_t gap = s[i].atMicros - s[i - 1].atMicros;
            if (gap <= pause) continue;
            Session less = s;
            for (size_t k = i; k < less.size(); k++) less[k].atMicros -= gap - pause;
            if (stillWrong(less)) s = less;
        }
    return s;
}

void keep(const std::string& name, const Session& s) {
    const char* const folder = std::getenv("FINDS");
    if (!folder) return;
    std::ofstream(std::string(folder) + "/" + name + ".session") << written(s);
}

Session aSetThatMeetsEveryRule() {
    Session s;
    const auto press = [&](int64_t atMs, int64_t lastsMs, int note) {
        s.push_back({ atMs * 1000, { kNoteOn, 0, (uint8_t)note, 100 } });
        s.push_back({ (atMs + lastsMs) * 1000, { kNoteOff, 0, (uint8_t)note, 0 } });
    };
    press(100, 50, kApcLooperNote(0));
    press(2100, 50, kApcLooperNote(0));
    press(3000, 50, kApcBtnHalfSpeed);
    press(3400, 50, kApcLooperNote(0));
    press(3700, 50, kApcLooperNote(0));
    press(6500, 50, kApcBtnPlay);
    press(7000, 300, kApcBtnShift);
    press(7100, 50, kApcBtnPlay);
    press(9500, 50, kApcLooperNote(1));
    inOrder(s);
    return s;
}

int tells(const std::string& path, const std::string& planted) {
    Session s;
    if (path == "every-rule") s = aSetThatMeetsEveryRule();
    else if (!readSession(path, s)) { std::printf("%s cannot be read\n", path.c_str()); return 2; }
    Instrument m;
    Judge judge(m);
    std::array<std::string, kLooperCount> before;
    size_t next = 0;
    const int64_t ends = (s.empty() ? 0 : s.back().atMicros) + kListensOnMicros;
    const auto now = [&] { return (double)(m.micros() - kPowerOnMicros) / 1e6; };
    bool said = false, done = false;
    const Fault fault = planted.empty() ? Fault::None : (Fault)std::atoi(planted.c_str());
    while (m.micros() - kPowerOnMicros < ends) {
        for (; next < s.size() && s[next].atMicros <= m.micros() - kPowerOnMicros; next++) {
            const MidiMsg& t = s[next].message;
            std::printf("%8.3f  %d %d %d %d\n", now(), t.type, t.channel, t.d1, t.d2);
            judge.beforeTouch(t);
            if (reaches(fault, s[next])) m.touch(t);
            judge.afterTouch();
        }
        m.playBlock();
        plant(fault, m, done);
        judge.afterBlock();
        for (int lp = 0; lp < kLooperCount; lp++) {
            std::ostringstream is;
            is << "engine " << (int)m.engine->takeState(lp) << (m.engine->holdsTake(lp) ? " holds" : "") << " length " << m.length(lp) << ", grid" << (m.grid->looperHasContent(lp) ? " content" : "") << (m.grid->looperPlaying(lp) ? " plays" : "")
               << (m.grid->looperRecording(lp) ? " records" : "") << (m.grid->looperFinishing(lp) ? " finishes" : "") << ", light " << m.light[(size_t)kApcLooperNote(lp)];
            if (is.str() == before[(size_t)lp]) continue;
            if (!before[(size_t)lp].empty()) std::printf("%8.3f  loop %d %s, place %.1f\n", now(), lp + 1, is.str().c_str(), m.place(lp));
            before[(size_t)lp] = is.str();
        }
        if (judge.found() && !std::exchange(said, true)) std::printf("%8.3f  %s %s\n", now(), kRuleNames[(int)judge.found()->rule], judge.found()->what.c_str());
    }
    return 0;
}

int searches(uint32_t firstSeed, int minutes, int seconds) {
    const auto until = std::chrono::steady_clock::now() + std::chrono::minutes(minutes);
    std::set<Rule> known;
    int runs = 0, finds = 0;
    long loops = 0;
    for (uint32_t seed = firstSeed; std::chrono::steady_clock::now() < until; seed++, runs++) {
        const Session session = Musician(seed, seconds).plays();
        const Verdict v = judged(session);
        loops += v.loopsMade;
        if (v.rule == Rule::None) continue;
        finds++;
        std::printf("FIND seed %u %s at %.3f s: %s\n", seed, kRuleNames[(int)v.rule], (double)v.atMicros / 1e6, v.what.c_str());
        if (!known.insert(v.rule).second) continue;
        const Session least = shortest(session, v.rule, Fault::None, 600);
        const Verdict still = judged(least);
        const std::string name = std::string(kRuleNames[(int)v.rule]) + "-" + std::to_string(seed);
        std::printf("SHORTEST %s, %zu of %zu messages: %s at %.3f s\n%s", name.c_str(), least.size(), session.size(), still.what.c_str(), (double)still.atMicros / 1e6, written(least).c_str());
        keep(name, least);
    }
    std::printf("random player: %d sets of %d s, %.1f hours played, %ld loops made, %d finds\n", runs, seconds, (double)runs * seconds / 3600.0, loops, finds);
    return finds || loops < runs ? 1 : 0;
}

int replays(const std::string& folder) {
    std::set<std::string> cases;
    if (DIR* const d = ::opendir(folder.c_str())) {
        while (const dirent* e = ::readdir(d)) if (std::string(e->d_name).find(".session") != std::string::npos) cases.insert(e->d_name);
        ::closedir(d);
    }
    int wrong = 0;
    for (const std::string& name : cases) {
        Session s;
        const bool read = readSession(folder + "/" + name, s) && !s.empty();
        const Verdict v = read ? judged(s) : Verdict{ Rule::Crash, 0, "the case cannot be read", 0, 0 };
        std::printf("%s %s %s %s\n", v.rule == Rule::None ? "PASS" : "FAIL", name.c_str(), kRuleNames[(int)v.rule], v.what.c_str());
        wrong += v.rule != Rule::None;
    }
    std::printf("random player: %zu kept cases, %d wrong\n", cases.size(), wrong);
    return wrong ? 1 : 0;
}

Session aTakeLeftRunning() {
    return { { 3000000, { kNoteOn, 0, (uint8_t)kApcLooperNote(0), 100 } }, { 3050000, { kNoteOff, 0, (uint8_t)kApcLooperNote(0), 0 } }, { 75000000, { kNoteOn, 1, 60, 100 } }, { 75100000, { kNoteOff, 1, 60, 0 } } };
}

int proves() {
    int wrong = 0;
    const Session s = aSetThatMeetsEveryRule();
    const Verdict clean = judged(s);
    std::printf("%s without a planted fault nothing is found %s %s\n", clean.rule == Rule::None ? "PASS" : "FAIL", kRuleNames[(int)clean.rule], clean.what.c_str());
    wrong += clean.rule != Rule::None;
    std::printf("%s the set makes its loops: %d\n", clean.loopsMade >= 2 ? "PASS" : "FAIL", clean.loopsMade);
    wrong += clean.loopsMade < 2;
    const unsigned usualRunSeconds = runMayTakeSeconds;
    for (const auto& [fault, rule] : kPlanted) {
        runMayTakeSeconds = fault == Fault::Hang ? 5 : usualRunSeconds;
        const Verdict v = judged(fault == Fault::TakeRunsOn ? aTakeLeftRunning() : s, fault);
        std::printf("%s planted for %s: %s %s\n", v.rule == rule ? "PASS" : "FAIL", kRuleNames[(int)rule], kRuleNames[(int)v.rule], v.what.c_str());
        wrong += v.rule != rule;
    }
    const Verdict whole = judged(aTakeLeftRunning());
    std::printf("%s a take left running ends by itself %s\n", whole.rule == Rule::None ? "PASS" : "FAIL", whole.what.c_str());
    wrong += whole.rule != Rule::None;
    const Session long_ = Musician(1, 20).plays();
    const Verdict slips = judged(long_, Fault::BrokenSound);
    const Session least = shortest(long_, Rule::FiniteSound, Fault::BrokenSound, 60);
    const bool shrinks = slips.rule == Rule::FiniteSound && least.size() <= 2;
    std::printf("%s a find is shrunk to its shortest list, %zu of %zu messages\n", shrinks ? "PASS" : "FAIL", least.size(), long_.size());
    return wrong || !shrinks ? 1 : 0;
}
}

int main(int argc, char** argv) {
    ::setenv("ALOOP_RUN_DIR", "/dev/null/aloop", 1);
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    const std::string what = argc > 1 ? argv[1] : "";
    if (what == "prove") return proves();
    if (what == "cases" && argc > 2) return replays(argv[2]);
    if (what == "search" && argc > 4) return searches((uint32_t)std::strtoul(argv[2], nullptr, 10), std::atoi(argv[3]), std::atoi(argv[4]));
    if (what == "tell" && argc > 2) return tells(argv[2], argc > 3 ? argv[3] : "");
    if (what == "show" && argc > 3) { std::printf("%s", written(Musician((uint32_t)std::strtoul(argv[2], nullptr, 10), std::atoi(argv[3])).plays()).c_str()); return 0; }
    std::fprintf(stderr, "usage: random-player prove | cases <folder> | search <first seed> <minutes> <seconds a set> | tell <session> [planted fault] | show <seed> <seconds>\n");
    return 2;
}
