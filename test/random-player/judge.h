#ifndef ALOOP_TEST_RANDOM_PLAYER_JUDGE_H
#define ALOOP_TEST_RANDOM_PLAYER_JUDGE_H

#include "instrument.h"

#include <bitset>
#include <optional>
#include <vector>

enum class Rule { None, Crash, Hang, SameAgain, FiniteSound, KeepsItsPlace, KeepsItsLength, KeepsItsSound, GridIsTheEngine, NothingHangs, LightsAreTrue, ClearAndBack, EveryPressAnswers, WritesOnlyWhenAsked, TakeEnds, ComesBackInPlace, Count };
constexpr const char* kRuleNames[] = { "none", "crash", "hang", "same-again", "finite-sound", "keeps-its-place", "keeps-its-length", "keeps-its-sound", "grid-is-the-engine", "nothing-hangs", "lights-are-true",
                                       "clear-and-back", "every-press-answers", "writes-only-when-asked", "take-ends", "comes-back-in-place" };
static_assert(sizeof(kRuleNames) / sizeof(kRuleNames[0]) == (size_t)Rule::Count);

struct Verdict {
    Rule rule = Rule::None;
    int64_t atMicros = 0;
    std::string what;
    uint64_t sum = 0;
    int loopsMade = 0;
};

class Judge {
public:
    static constexpr int kSoundEveryBlocks = 375;
    static constexpr int64_t kAtRestAfterMicros = 1500000;
    static constexpr int64_t kLightsFollowWithinMicros = 200000;
    static constexpr int64_t kTakeMayRunOnMicros = 70000000;
    static constexpr double kUnknownStep = -1.0;
    static constexpr float kMovesByItself = -1.0f;
    static constexpr float kStillWritten = -2.0f;
    static constexpr double kPlaceSlack = 1e-3;
    static constexpr double kComesBackWithin = 1.5;
    static constexpr float kLoudestSound = 64.0f;

    explicit Judge(Instrument& instrument) : m(instrument) {}

    const std::optional<Verdict>& found() const { return m_found; }
    uint64_t sum() const { return m_sum; }
    int loopsMade() const { return m_loopsMade; }

    void beforeTouch(const MidiMsg& raw) {
        if (lettingGo(raw)) {
            handLetsGo(handOf(raw));
            return;
        }
        const MidiMsg t = heardAs(raw);
        m_pressed = lands(t) && t.channel == kApcPadChannel;
        m_wasClear = m_pressed && t.d1 == kApcBtnPlay;
        if (!lifts(t)) m_backDueAt.reset();
        if (m_wasClear && !m.grid->shiftHeld() && nobodyTouches() && settledForAWhile() && !anyTakeRuns()) {
            m_beforeClear = remember();
            m_clearedAndNothingSince = true;
        } else if (m_clearedAndNothingSince && !(t.d1 == kApcBtnPlay || t.d1 == kApcBtnShift) && !lifts(t)) m_clearedAndNothingSince = false;
        m_undoes = m_wasClear && m.grid->shiftHeld() && m_clearedAndNothingSince;
        const int looper = m_pressed && t.d1 < kApcRows * kApcCols ? gridLooperIndex(t.d1 / kApcCols, t.d1 % kApcCols) : -1;
        m_plainLoopPad = looper >= 0 && nobodyTouches() && !m.grid->looperFinishing(looper) ? looper : -1;
        if (m_plainLoopPad >= 0) m_padBefore = padState(looper);
        if (lands(t)) m_down.set((size_t)fingerOf(raw));
        if (lifts(t)) m_down.reset((size_t)fingerOf(raw));
        if (t.type == kControlChange && t.d1 == kSustainCc) m_pedal.set((size_t)handOf(raw), t.d2 >= 64);
        if (m_pressed && t.d1 == kApcBtnRec) m_savesAllowed++;
        m_lastTouch = m.micros();
    }
    void afterTouch() {
        if (m_plainLoopPad >= 0 && padState(m_plainLoopPad) == m_padBefore) say(Rule::EveryPressAnswers, "a press on loop pad " + std::to_string(m_plainLoopPad) + " with nothing else held changed nothing");
        if (m_undoes) {
            m_backDueAt = m.micros() + 300000;
            m_clearedAndNothingSince = false;
        }
    }

    void afterBlock() {
        for (const float x : m.out) {
            if (!std::isfinite(x) || std::fabs(x) > kLoudestSound) { say(Rule::FiniteSound, "the sound is " + std::to_string(x)); break; }
            uint32_t bits;
            std::memcpy(&bits, &x, sizeof bits);
            add(bits);
        }
        for (int lp = 0; lp < kLooperCount; lp++) followLoop(lp);
        m_speedBefore = m.speed;
        m_masterBefore = m.masterLength;
        if (on_stage::saves > m_savesAllowed) say(Rule::WritesOnlyWhenAsked, "a performance was saved without REC");
        if (m_backDueAt && m.micros() >= *m_backDueAt) {
            m_backDueAt.reset();
            const std::string differs = differenceFrom(m_beforeClear);
            if (!differs.empty()) say(Rule::ClearAndBack, "after PLAY and SHIFT + PLAY " + differs);
        }
        if (nobodyTouches() && m.micros() - m_lastTouch >= kAtRestAfterMicros && m.block % 75 == 0) atRest();
    }

private:
    struct LoopSeen {
        uint32_t serial = 0;
        bool settled = false;
        double place = 0.0, length = 0.0, step = 0.0;
        int stepsSeen = 0;
        uint64_t sound = 0;
        bool heard = false;
        int64_t runsSince = 0;
        int64_t lightWrongSince = 0;
        bool away = false;
        double placeAway = 0.0, lengthAway = 1.0;
        int blocksBack = 0;
    };
    struct Remembered {
        struct Loop { bool content, playing; double length; uint64_t sound; double place, step; };
        std::array<Loop, kLooperCount> loops{};
        std::vector<std::pair<std::string, float>> values;
        std::vector<float> effects;
        long block = 0;
    };
    using PadState = std::array<bool, 4>;

    Instrument& m;
    std::optional<Verdict> m_found;
    uint64_t m_sum = 1469598103934665603ull;
    int m_loopsMade = 0;
    std::bitset<16 * kHands * 128> m_down;
    std::bitset<kHands> m_pedal;
    int64_t m_lastTouch = 0;
    std::array<LoopSeen, kLooperCount> m_loops{};
    float m_speedBefore = 1.0f, m_masterBefore = 0.0f;
    Remembered m_beforeClear;
    bool m_clearedAndNothingSince = false, m_undoes = false, m_wasClear = false, m_pressed = false;
    std::optional<int64_t> m_backDueAt;
    int m_plainLoopPad = -1;
    PadState m_padBefore{};
    int m_savesAllowed = 0;

    void say(Rule rule, const std::string& what) { if (!m_found) m_found = Verdict{ rule, m.micros() - kPowerOnMicros, what, 0, 0 }; }
    void add(uint32_t bits) { for (int k = 0; k < 4; k++) m_sum = (m_sum ^ (bits >> (8 * k) & 255u)) * 1099511628211ull; }
    void handLetsGo(int hand) {
        for (size_t finger = 0; finger < m_down.size(); finger++)
            if ((int)(finger >> 11) == hand) m_down.reset(finger);
        m_pedal.reset((size_t)hand);
        m_clearedAndNothingSince = m_undoes = m_pressed = false;
        m_plainLoopPad = -1;
        m_lastTouch = m.micros();
    }
    bool nobodyTouches() const { return m_down.none() && m_pedal.none(); }
    bool settledForAWhile() const { return m.micros() - m_lastTouch >= kAtRestAfterMicros; }
    bool anyTakeRuns() const {
        for (int lp = 0; lp < kLooperCount; lp++) if (m.grid->looperRecording(lp) || m.grid->looperFinishing(lp) || runs(m.engine->takeState(lp))) return true;
        return false;
    }
    static bool runs(LoopEngine::TakeState s) { return s == LoopEngine::TakeState::Recording || s == LoopEngine::TakeState::Settling; }
    PadState padState(int lp) const { return { m.grid->looperHasContent(lp), m.grid->looperPlaying(lp), m.grid->looperRecording(lp), m.grid->looperFinishing(lp) }; }

    uint64_t soundOf(int lp) const {
        LoopEngine::StoredTake take;
        take.track.reserve(&samplePool(), LoopEngine::kMaxLen);
        m.engine->describeTake(lp, 0.0, take);
        uint64_t sum = 1469598103934665603ull;
        if (!m.engine->shareTake(lp, take)) return sum;
        for (int at = 0; at < (int)take.wlen; at += 97) {
            const float x = take.track.read(at);
            uint32_t bits;
            std::memcpy(&bits, &x, sizeof bits);
            sum = (sum ^ bits) * 1099511628211ull;
        }
        return sum;
    }

    void followLoop(int lp) {
        LoopSeen& seen = m_loops[(size_t)lp];
        const uint32_t serial = m.engine->takeSerial(lp);
        const LoopEngine::TakeState state = m.engine->takeState(lp);
        const bool settled = state == LoopEngine::TakeState::Settled && m.engine->holdsTake(lp);
        const double place = m.place(lp), length = m.length(lp);
        const std::string pad = "loop " + std::to_string(lp + 1);
        const bool sameTake = seen.settled && serial == seen.serial && (settled || state == LoopEngine::TakeState::Settling);
        if (sameTake && length != seen.length) say(Rule::KeepsItsLength, pad + " went from " + std::to_string(seen.length) + " to " + std::to_string(length) + " samples");
        if (settled && !sameTake && !seen.away) seen.step = kUnknownStep;
        if (settled && sameTake) {
            const double step = std::fmod(place - seen.place + 2.0 * length, length);
            const bool sameClock = m.speed == m_speedBefore && m.masterLength == m_masterBefore && m.masterLength > 0.0f;
            if (!sameClock) seen.stepsSeen = 0;
            else if (seen.stepsSeen++ >= 2) {
                const double off = std::fabs(step - seen.step);
                if (std::min(off, length - off) > kPlaceSlack) say(Rule::KeepsItsPlace, pad + " moved " + std::to_string(step) + " samples in a block after " + std::to_string(seen.step));
            }
            seen.step = step;
            if ((m.block + lp) % kSoundEveryBlocks == 0) {
                const uint64_t sound = soundOf(lp);
                if (seen.heard && sound != seen.sound) say(Rule::KeepsItsSound, pad + " is no longer what was recorded");
                seen.sound = sound;
                seen.heard = true;
            }
        } else {
            seen.stepsSeen = 0;
            seen.heard = false;
        }
        followWhileAway(seen, settled, state, place, length, pad);
        if (settled && !seen.settled) m_loopsMade++;
        seen.serial = serial;
        seen.settled = settled;
        seen.place = place;
        seen.length = length;
        if (!runs(state) && !m.grid->looperRecording(lp)) seen.runsSince = 0;
        else if (!seen.runsSince) seen.runsSince = m.micros();
        else if (m.micros() - seen.runsSince > kTakeMayRunOnMicros) say(Rule::TakeEnds, pad + " has been recording or finishing for longer than the longest loop");
    }

    void followWhileAway(LoopSeen& seen, bool settled, LoopEngine::TakeState state, double place, double length, const std::string& pad) {
        const bool sameClock = m.speed == m_speedBefore && m.masterLength == m_masterBefore && m.masterLength > 0.0f;
        if (seen.settled && seen.step != kUnknownStep && state == LoopEngine::TakeState::Empty) {
            seen.away = true;
            seen.placeAway = seen.place;
            seen.lengthAway = seen.length;
            seen.blocksBack = 0;
        }
        if (!seen.away) return;
        if (!sameClock || runs(state)) { seen.away = false; return; }
        seen.placeAway = std::fmod(seen.placeAway + seen.step, seen.lengthAway);
        if (!settled) return;
        if (seen.blocksBack++ < 3) return;
        seen.away = false;
        if (length != seen.lengthAway) return;
        const double off = std::fabs(place - seen.placeAway);
        if (std::min(off, length - off) > kComesBackWithin) say(Rule::ComesBackInPlace, pad + " was brought back " + std::to_string(place - seen.placeAway) + " samples away from where it would be");
    }

    void atRest() {
        for (int lp = 0; lp < kLooperCount; lp++) {
            const std::string pad = "loop " + std::to_string(lp + 1);
            const LoopEngine::TakeState state = m.engine->takeState(lp);
            const bool held = state != LoopEngine::TakeState::Empty;
            if (!runs(state) && !m.grid->looperRecording(lp) && !m.grid->looperFinishing(lp) && held != m.grid->looperHasContent(lp))
                say(Rule::GridIsTheEngine, pad + (held ? " sounds in the engine and is empty on the grid" : " is empty in the engine and there on the grid"));
            if (held && !runs(state) && !m.grid->looperRecording(lp) && m.grid->looperPlaying(lp) != (*m.zone(lp, "play") > 0.5f)) say(Rule::GridIsTheEngine, pad + " plays on one side only");
            const int shown = m.light[(size_t)kApcLooperNote(lp)];
            const bool turns = held && m.grid->landingIsChosen() && m.grid->looperPlaysAfterTheLanding(lp) != m.grid->looperPlaying(lp);
            const int wanted = m.grid->looperFinishing(lp) ? shown : m.grid->looperRecording(lp) ? kLedRedBlink : !held ? kLedOff : turns ? (m.grid->looperPlaying(lp) ? kLedYellow : kLedGreenBlink) : *m.zone(lp, "play") > 0.5f ? kLedGreen : kLedYellowBlink;
            int64_t& since = m_loops[(size_t)lp].lightWrongSince;
            if (shown == wanted) since = 0;
            else if (!since) since = m.micros();
            else if (m.micros() - since > kLightsFollowWithinMicros) say(Rule::LightsAreTrue, pad + " shows light " + std::to_string(shown) + " and should show " + std::to_string(wanted));
        }
        const bool liveAutomationOwnsTheDials = m.grid->liveIsAutomated() && m.grid->heldRow() && m.grid->heldRow()->held == Hold::Automation && !m.grid->automationIsHeld();
        if (m.grid->heldRow() && !liveAutomationOwnsTheDials) say(Rule::NothingHangs, std::string("the hold ") + m.grid->heldRow()->name + " is still there with no finger on it");
        for (const HoldRow& row : kHoldTable) if (row.returns && m.grid->isAway(row.held)) say(Rule::NothingHangs, std::string("the dials lent by ") + row.name + " did not come back");
        for (const char* held : { "cmd/halfspeed", "cmd/doublespeed", "fx/microrepeat_div", "fx/monitorfold" }) if (m.params->get(held) != 0.0f) say(Rule::NothingHangs, std::string(held) + " stays on with no finger down");
        if (m.params->get("cmd/sustain_latch") < 0.5f)
            for (int v = 0; v < kTransposeVoices; v++) if (m.params->get("fx/xpose" + std::to_string(v) + "/gate") > 0.5f) say(Rule::NothingHangs, "a note of the pitch keys hangs");
    }

    float effectOf(int host, int effect) const {
        const auto& lane = m.grid->automation().moves().all()[(size_t)host][(size_t)effect];
        return lane.writes ? kStillWritten : !lane.cells.empty() ? kMovesByItself : volumeEffects().amount(host, effect);
    }
    Remembered remember() const {
        Remembered now;
        for (int lp = 0; lp < kLooperCount; lp++) now.loops[(size_t)lp] = { m.grid->looperHasContent(lp), m.grid->looperPlaying(lp), m.grid->looperHasContent(lp) ? m.length(lp) : 0.0, m.grid->looperHasContent(lp) ? soundOf(lp) : 0, m.place(lp), m_loops[(size_t)lp].stepsSeen > 0 ? m_loops[(size_t)lp].step : kUnknownStep };
        now.block = m.block;
        m.params->forEachKept([&](const std::string& name, int slot) { now.values.emplace_back(name, m.params->getBySlot(slot)); });
        for (int host = 0; host < kLooperCount; host++) for (int e = 0; e < kVolumeEffects; e++) now.effects.push_back(effectOf(host, e));
        return now;
    }
    std::string differenceFrom(const Remembered& before) const {
        const Remembered now = remember();
        for (int lp = 0; lp < kLooperCount; lp++) {
            const auto &a = before.loops[(size_t)lp], &b = now.loops[(size_t)lp];
            const std::string pad = "loop " + std::to_string(lp + 1);
            if (a.content != b.content) return pad + (b.content ? " is there and was not" : " is missing");
            if (a.playing != b.playing) return pad + (b.playing ? " plays and did not" : " does not play and did");
            if (a.length != b.length) return pad + " has another length";
            if (a.sound != b.sound) return pad + " sounds different";
        }
        const std::string apart = movedApart(before, now);
        if (!apart.empty()) return apart;
        for (size_t i = 0; i < before.values.size() && i < now.values.size(); i++)
            if (std::fabs(before.values[i].second - now.values[i].second) > 1e-5f && !movesByItself(before.values[i].first) && !ofAnEmptyLoop(before.values[i].first, now)) return before.values[i].first + " is " + std::to_string(now.values[i].second) + " and was " + std::to_string(before.values[i].second);
        for (size_t i = 0; i < before.effects.size(); i++)
            if (before.effects[i] != kStillWritten && before.effects[i] != now.effects[i]) return "the volume effects differ";
        return {};
    }
    static std::string movedApart(const Remembered& before, const Remembered& now) {
        for (int one = 0; one < kLooperCount; one++)
            for (int other = one + 1; other < kLooperCount; other++) {
                const auto &a = before.loops[(size_t)one], &b = before.loops[(size_t)other], &c = now.loops[(size_t)one], &d = now.loops[(size_t)other];
                if (!a.content || !b.content) continue;
                const double shorter = std::min(a.length, b.length), longer = std::max(a.length, b.length);
                if (std::fabs(longer - std::round(longer / shorter) * shorter) > 0.5) continue;
                if (a.step == kUnknownStep || b.step == kUnknownStep) continue;
                const double drift = (a.step - b.step) * (double)(now.block - before.block);
                const double off = std::fabs(std::remainder((c.place - d.place) - (a.place - b.place) - drift, shorter));
                if (off > kComesBackWithin) return "loops " + std::to_string(one + 1) + " and " + std::to_string(other + 1) + " stand " + std::to_string(off) + " samples further apart";
            }
        return {};
    }
    static bool ofAnEmptyLoop(const std::string& name, const Remembered& now) {
        if (name.rfind("looper", 0) != 0) return false;
        const int lp = std::atoi(name.c_str() + 6);
        return lp >= 0 && lp < kLooperCount && !now.loops[(size_t)lp].content;
    }
    bool movesByItself(const std::string& name) const {
        for (int lp = 0; lp < kLooperCount; lp++) if (name == "looper" + std::to_string(lp) + "/vol") return m.grid->loopMoves().repeats(lp, (int)LoopValue::Level);
        return false;
    }
};

#endif
