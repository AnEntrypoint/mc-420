#ifndef ALOOP_KEYBOARD_SCREEN_H
#define ALOOP_KEYBOARD_SCREEN_H

#include "loop_outlines.h"

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aloop {

enum class KeyboardLoop : uint8_t { Empty, Records, Finishing, Plays, Muted };
enum class KeyboardPending : uint8_t { Nothing, LoopFinishes };
enum class KeyboardHold : uint8_t { Nothing, ErasesLoop, ClearsAll };
enum class KeyboardUndo : uint8_t { Nothing, LoopErase, ClearAll, Other, Take };

struct KeyboardView {
    static constexpr int kLoops = 20;
    static constexpr int kValues = 12;
    enum Name : uint8_t { kDialPageName, kSoundName, kFamilyName, kNames };
    static constexpr std::array<uint8_t, kNames> kNameNumbers{ 32, 34, 35 };
    static constexpr int kSynthParameters = 35;
    static constexpr int kSynthValues = kSynthParameters + 1;
    static constexpr int kSynthLengthNumber = 45;
    static constexpr int synthNumber(int value) { return value < kSynthParameters ? value : kSynthLengthNumber; }
    static constexpr int kHeldPages = 2;
    static constexpr size_t kLongestName = 10;
    enum Switch : uint8_t { kAnyWholeBeat = 1, kInput1Processed = 2, kInput2Processed = 4 };
    enum Flag : uint8_t { kTempoValid = 1, kBeatShared = 2, kKoFollows = 4, kKoRuns = 8, kKoHasOurClock = 16 };

    struct Loop {
        KeyboardLoop state = KeyboardLoop::Empty;
        uint8_t volume = 0;
        uint8_t holds = 0;
        double beats = 0.0;
        double position = 0.0;
        bool operator==(const Loop& o) const { return state == o.state && volume == o.volume && (int)(beats * 64.0) == (int)(o.beats * 64.0); }
    };

    uint8_t flags = 0;
    bool beatKnown = false;
    double beat = 0.0;
    double bpm = 0.0;
    int phraseBeats = 0;
    double phrasePosition = 0.0;
    uint8_t save = 0;
    uint32_t savedPlaces = 0;
    static constexpr uint8_t kNoneChosen = 127;
    uint8_t gateMode = 0;
    uint8_t switches = 0;
    uint8_t sound = kNoneChosen;
    uint8_t kit = kNoneChosen;
    std::array<Loop, kLoops> loops{};
    std::array<uint8_t, kValues> values{};
    std::array<std::array<char, kLongestName + 1>, kNames> names{};
    KeyboardHold hold = KeyboardHold::Nothing;
    uint8_t heldLoop = 0;
    int64_t heldMicros = 0;
    int64_t holdNeedsMicros = 0;
    KeyboardUndo undo = KeyboardUndo::Nothing;
    uint8_t undoLoop = 0;
    bool lendsDials = false;
    bool limits = false;
    std::array<LoopOutline, kLoops> outlines{};
    KeyboardPending pending = KeyboardPending::Nothing;
    uint8_t pendingLoop = 0;
    double pendingBeats = 0.0;
    std::array<uint8_t, kSynthValues> synth{};
    std::array<uint8_t, kHeldPages> heldDialsMissing{};
    uint64_t synthMissing = 0;
    uint8_t dialsWithAMove = 0;
    uint64_t synthWithAMove = 0;
    int synthTurnedLast = -1;
    std::array<char, kLongestName + 1> synthText{};

    void name(int slot, const char* text) {
        auto& to = names[(size_t)slot];
        size_t n = 0;
        for (; text[n] && n < kLongestName; n++) to[n] = text[n] >= 32 && text[n] < 127 ? text[n] : '?';
        std::fill(to.begin() + (long)n, to.end(), 0);
    }
};

class KeyboardScreen {
public:
    static constexpr double kMayBeOffBeats = 1.0 / 32.0;
    static constexpr int64_t kPositionRestsMicros = 250000;
    static constexpr int64_t kVolumeRestsMicros = 100000;
    static constexpr int64_t kLimitingShowsMicros = 500000;
    static constexpr int kIntervalsPerFrame = 2;
    static constexpr int kSynthValuesInAFrame = 16;
    static constexpr int64_t kSynthTextRestsMicros = 100000;
    static constexpr int64_t kTurnEndsMicros = 120000;
    static constexpr int64_t kLongTurnIsToldEveryMicros = 250000;
    static constexpr int kMoreThanATurn = 3;
    static constexpr size_t kLargestFrame = 28;
    static constexpr double kBeatsCounted = 128.0;

    void forget() { *this = KeyboardScreen(); }
    bool toldTheStates() const { return statesKnown_; }
    int64_t nextFrameAtMicros() const { return nextFrameAtMicros_; }

    template <class Send>
    int64_t serve(const KeyboardView& view, bool everything, int64_t nowMicros, int64_t intervalMicros, Send&& send) {
        if (nowMicros < nextFrameAtMicros_) return nextFrameAtMicros_;
        Frame frame;
        if (!next(view, everything || view.lendsDials, nowMicros, frame)) return nowMicros + kLookAgainMicros;
        frame.add(0xF7);
        send(frame.bytes, frame.size);
        return nextFrameAtMicros_ = nowMicros + intervalMicros * kIntervalsPerFrame;
    }

private:
    static constexpr int64_t kLookAgainMicros = 50000;
    static constexpr int64_t kLongAgo = INT64_MIN / 2;
    enum Type : uint8_t { kTime = 0x10, kLoop, kName, kValuesType, kHold, kUndo, kLimiting, kSavedPlaces = 0x18, kSynth, kSynthText, kNotThere, kStates, kOutline, kHolds, kPending, kModes = 0x21, kMoves, kChoice };
    static double wrapped(double beats, double length) {
        if (length <= 0.0) return beats;
        const double rest = std::fmod(beats, length);
        return rest < 0.0 ? rest + length : rest;
    }

    using Pairs = std::array<uint8_t, KeyboardView::kLoops / 2>;

    struct Frame {
        uint8_t bytes[kLargestFrame] = { 0xF0, 0x7D, 0x4D, 0x34, 1 };
        size_t size = 5;
        void add(uint8_t b) { if (size < sizeof bytes) bytes[size++] = b; }
        void add14(int64_t v) {
            const int whole = (int)std::clamp<int64_t>(v, 0, 16383);
            add((uint8_t)(whole & 127));
            add((uint8_t)(whole >> 7));
        }
        void addWhenThatWas(const KeyboardView& v) {
            if (v.beatKnown) add14((int64_t)(wrapped(v.beat, kBeatsCounted) * 64.0));
        }
    };

    static bool isOff(double shown, double real, double length) {
        double off = std::fabs(shown - real);
        if (length > 0.0) off = std::min(off, std::fabs(length - off));
        return off > kMayBeOffBeats;
    }

    double keyboardBeats(int64_t at) const { return beats_ + (double)(at - beatsAtMicros_) * (double)bpm10_ / 600e6; }

    bool next(const KeyboardView& v, bool dials, int64_t now, Frame& f) {
        if (statesChanged(v, f) || holdChanged(v, f) || timeChanged(v, now, f) || loopChanged(v, now, LoopNews::Place, f) || pendingChanged(v, f) || undoChanged(v, f) || savedPlacesChanged(v, f) || modesChanged(v, f) || choiceChanged(v, f) || missingChanged(v, f)) return true;
        const bool valuesRest = valuesTurn_.mayBeTold(v.values, now), synthRests = synthTurn_.mayBeTold(v.synth, now);
        if (dials && (movesChanged(v, f) || (valuesRest && valuesChanged(v, f)) || (synthRests && synthChanged(v, f)) || synthTextChanged(v, now, f) || nameChanged(v, f))) return true;
        return holdsChanged(v, f) || loopChanged(v, now, LoopNews::Volume, f) || outlineChanged(v, f) || limitingChanged(v, now, f);
    }

    template <class Of>
    static Pairs inPairs(const KeyboardView& v, Of&& of) {
        Pairs pairs{};
        for (size_t p = 0; p < pairs.size(); p++) pairs[p] = (uint8_t)(of(v.loops[2 * p]) | of(v.loops[2 * p + 1]) << 3);
        return pairs;
    }

    bool statesChanged(const KeyboardView& v, Frame& f) {
        const Pairs now = inPairs(v, [](const KeyboardView::Loop& loop) { return (uint8_t)loop.state; });
        if (statesKnown_ && now == states_) return false;
        statesKnown_ = true;
        states_ = now;
        for (int n = 0; n < KeyboardView::kLoops; n++) {
            if (v.loops[(size_t)n].state != KeyboardLoop::Empty) continue;
            loops_[(size_t)n].known = false;
            outlinesTold_[(size_t)n] = {};
        }
        f.add(kStates);
        for (const uint8_t pair : now) f.add(pair);
        return true;
    }

    bool holdsChanged(const KeyboardView& v, Frame& f) {
        const Pairs now = inPairs(v, [](const KeyboardView::Loop& loop) { return loop.state == KeyboardLoop::Empty || loop.state == KeyboardLoop::Records ? (uint8_t)0 : loop.holds; });
        if (now == holds_) return false;
        holds_ = now;
        f.add(kHolds);
        for (const uint8_t pair : now) f.add(pair);
        return true;
    }

    bool outlineChanged(const KeyboardView& v, Frame& f) {
        for (int n = 0; n < KeyboardView::kLoops; n++) {
            const LoopOutline& outline = v.outlines[(size_t)n];
            if (v.loops[(size_t)n].state == KeyboardLoop::Empty) continue;
            for (int group = 0; group < kOutlineGroups; group++) {
                if (group >= (int)outline.groups) break;
                uint16_t& told = outlinesTold_[(size_t)n][(size_t)group];
                const uint16_t now = outline.knows(group) ? outline.versions[(size_t)group] : 0;
                const bool isNews = now != 0 && now != told;
                told = now;
                if (!isNews) continue;
                f.add(kOutline);
                f.add((uint8_t)n);
                f.add((uint8_t)(group | (outline.groups - 1) << 2));
                const uint8_t* const parts = outline.parts.data() + group * kOutlineParts;
                for (int part = 0; part < kOutlineParts; part += 2) f.add((uint8_t)((parts[part] & 7) | (parts[part + 1] & 7) << 3));
                return true;
            }
        }
        return false;
    }

    bool limitingChanged(const KeyboardView& v, int64_t now, Frame& f) {
        if (v.limits) limitedAtMicros_ = now;
        const bool limiting = now - limitedAtMicros_ < kLimitingShowsMicros;
        if (limiting == limiting_) return false;
        limiting_ = limiting;
        f.add(kLimiting);
        f.add(limiting ? 1 : 0);
        return true;
    }

    bool pendingChanged(const KeyboardView& v, Frame& f) {
        if (pending_ == v.pending && (v.pending == KeyboardPending::Nothing || pendingLoop_ == v.pendingLoop)) return false;
        pending_ = v.pending;
        pendingLoop_ = v.pendingLoop;
        f.add(kPending);
        f.add((uint8_t)v.pending);
        f.add(v.pendingLoop);
        f.add14((int64_t)(v.pendingBeats * 64.0));
        f.addWhenThatWas(v);
        return true;
    }

    bool missingChanged(const KeyboardView& v, Frame& f) {
        if (missingKnown_ && heldDialsMissing_ == v.heldDialsMissing && synthMissing_ == v.synthMissing) return false;
        missingKnown_ = true;
        heldDialsMissing_ = v.heldDialsMissing;
        synthMissing_ = v.synthMissing;
        f.add(kNotThere);
        for (const uint8_t page : v.heldDialsMissing) f.add14(page);
        addSynthNumbers(v.synthMissing, f);
        return true;
    }

    static void addSynthNumbers(uint64_t numbers, Frame& f) {
        for (int first = 0; first < KeyboardView::kSynthParameters; first += 7) f.add((uint8_t)(numbers >> first & 127));
    }

    bool movesChanged(const KeyboardView& v, Frame& f) {
        if (dialsWithAMove_ == v.dialsWithAMove && synthWithAMove_ == v.synthWithAMove) return false;
        dialsWithAMove_ = v.dialsWithAMove;
        synthWithAMove_ = v.synthWithAMove;
        f.add(kMoves);
        f.add14(v.dialsWithAMove);
        addSynthNumbers(v.synthWithAMove, f);
        return true;
    }

    bool synthChanged(const KeyboardView& v, Frame& f) {
        const auto differs = [&](int n) { return !(v.synthMissing >> n & 1u) && (!(synthKnown_ >> n & 1u) || synth_[(size_t)n] != v.synth[(size_t)n]); };
        int first = 0;
        while (first < KeyboardView::kSynthValues && !differs(first)) first++;
        if (first == KeyboardView::kSynthValues) return false;
        const int endsAt = first < KeyboardView::kSynthParameters ? KeyboardView::kSynthParameters : KeyboardView::kSynthValues;
        int last = std::min(first + kSynthValuesInAFrame, endsAt) - 1;
        while (!differs(last)) last--;
        f.add(kSynth);
        f.add((uint8_t)KeyboardView::synthNumber(first));
        for (int n = first; n <= last; n++) {
            f.add(synth_[(size_t)n] = v.synth[(size_t)n]);
            synthKnown_ |= 1ull << n;
        }
        return true;
    }

    bool synthTextChanged(const KeyboardView& v, int64_t now, Frame& f) {
        if (v.synthTurnedLast < 0 || (synthTurnedLast_ == v.synthTurnedLast && synthText_ == v.synthText) || now - synthTextAtMicros_ < kSynthTextRestsMicros) return false;
        synthTurnedLast_ = v.synthTurnedLast;
        synthText_ = v.synthText;
        synthTextAtMicros_ = now;
        f.add(kSynthText);
        f.add((uint8_t)v.synthTurnedLast);
        for (const char* text = v.synthText.data(); *text; text++) f.add((uint8_t)*text);
        return true;
    }

    bool holdChanged(const KeyboardView& v, Frame& f) {
        if (holdKnown_ && hold_ == v.hold && (v.hold != KeyboardHold::ErasesLoop || heldLoop_ == v.heldLoop)) return false;
        holdKnown_ = true;
        hold_ = v.hold;
        heldLoop_ = v.heldLoop;
        f.add(kHold);
        f.add((uint8_t)v.hold);
        f.add(v.heldLoop);
        f.add14(v.heldMicros / 10000);
        f.add14(v.holdNeedsMicros / 10000);
        return true;
    }

    enum class LoopNews : uint8_t { Place, Volume };
    bool loopChanged(const KeyboardView& v, int64_t now, LoopNews news, Frame& f) {
        for (int turn = 0; turn < KeyboardView::kLoops; turn++) {
            const int n = (nextLoop_ + turn) % KeyboardView::kLoops;
            const KeyboardView::Loop& loop = v.loops[(size_t)n];
            if (loop.state == KeyboardLoop::Empty) continue;
            ShownLoop& shown = loops_[(size_t)n];
            const bool runs = loop.beats > 0.0 || loop.state == KeyboardLoop::Records;
            const double shownAt = wrapped(shown.position + keyboardBeats(now) - shown.atBeats, loop.beats);
            const bool differs = !(shown.loop == loop) && now - shown.atMicros >= kVolumeRestsMicros;
            const bool drifted = runs && bpm10_ > 0 && now - shown.atMicros >= kPositionRestsMicros && isOff(shownAt, loop.position, loop.beats);
            const bool newLength = shown.loop.beats != loop.beats && differs;
            const bool isNews = news == LoopNews::Place ? startsOrStops(shown, loop) || drifted || newLength : differs && shown.loop.volume != loop.volume;
            if (!isNews) continue;
            shown = { true, loop, loop.position, keyboardBeats(now), now };
            nextLoop_ = (n + 1) % KeyboardView::kLoops;
            f.add(kLoop);
            f.add((uint8_t)n);
            f.add((uint8_t)loop.state);
            f.add(loop.volume);
            f.add14((int64_t)(loop.beats * 64.0));
            f.add14(runs ? (int64_t)(loop.position * 64.0) : 0);
            f.addWhenThatWas(v);
            return true;
        }
        return false;
    }

    struct ShownLoop;
    static bool startsOrStops(const ShownLoop& shown, const KeyboardView::Loop& loop) {
        return !shown.known || (shown.loop.state == KeyboardLoop::Records) != (loop.state == KeyboardLoop::Records);
    }

    bool timeChanged(const KeyboardView& v, int64_t now, Frame& f) {
        const bool valid = v.flags & KeyboardView::kTempoValid;
        const int beats = valid && v.phraseBeats <= 127 ? v.phraseBeats : 0;
        const double bpm10 = valid ? v.bpm * 10.0 : 0.0;
        const double shownAt = wrapped(phrasePosition_ + keyboardBeats(now) - phraseAtBeats_, beats);
        const bool differs = !timeKnown_ || flags_ != v.flags || save_ != v.save || phraseBeats_ != beats || std::fabs(bpm10 - bpm10_) > 0.6;
        const bool drifted = beats > 0 && now - timeAtMicros_ >= kPositionRestsMicros && isOff(shownAt, v.phrasePosition, beats);
        if (!differs && !drifted) return false;
        beats_ = keyboardBeats(now);
        beatsAtMicros_ = timeAtMicros_ = now;
        bpm10_ = (int)std::lround(bpm10);
        phraseAtBeats_ = beats_;
        phrasePosition_ = v.phrasePosition;
        phraseBeats_ = beats;
        flags_ = v.flags;
        save_ = v.save;
        timeKnown_ = true;
        f.add(kTime);
        f.add(v.flags);
        f.add14(bpm10_);
        f.add((uint8_t)beats);
        f.add14(beats ? (int64_t)(v.phrasePosition * 64.0) : 0);
        f.add(v.save);
        f.addWhenThatWas(v);
        return true;
    }

    bool undoChanged(const KeyboardView& v, Frame& f) {
        if (undoKnown_ && undo_ == v.undo && undoLoop_ == v.undoLoop) return false;
        undoKnown_ = true;
        undo_ = v.undo;
        undoLoop_ = v.undoLoop;
        f.add(kUndo);
        f.add((uint8_t)v.undo);
        f.add(v.undoLoop);
        return true;
    }

    bool savedPlacesChanged(const KeyboardView& v, Frame& f) {
        if (savedPlaces_ == v.savedPlaces) return false;
        savedPlaces_ = v.savedPlaces;
        f.add(kSavedPlaces);
        f.add14(v.savedPlaces);
        return true;
    }

    bool modesChanged(const KeyboardView& v, Frame& f) {
        if (modesKnown_ && gateMode_ == v.gateMode && switches_ == v.switches) return false;
        modesKnown_ = true;
        gateMode_ = v.gateMode;
        switches_ = v.switches;
        f.add(kModes);
        f.add(v.gateMode);
        f.add(v.switches);
        return true;
    }

    bool choiceChanged(const KeyboardView& v, Frame& f) {
        if (sound_ == v.sound && kit_ == v.kit) return false;
        sound_ = v.sound;
        kit_ = v.kit;
        f.add(kChoice);
        f.add(v.sound);
        f.add(v.kit);
        return true;
    }

    bool valuesChanged(const KeyboardView& v, Frame& f) {
        size_t first = 0, last = v.values.size() - 1;
        while (first <= last && valuesKnown_ && values_[first] == v.values[first]) first++;
        while (last > first && valuesKnown_ && values_[last] == v.values[last]) last--;
        if (first > last) return false;
        f.add(kValuesType);
        f.add((uint8_t)first);
        for (size_t slot = first; slot <= last; slot++) f.add(v.values[slot]);
        values_ = v.values;
        valuesKnown_ = true;
        return true;
    }

    bool nameChanged(const KeyboardView& v, Frame& f) {
        for (size_t name = 0; name < v.names.size(); name++) {
            if (nameKnown_[name] && names_[name] == v.names[name]) continue;
            nameKnown_[name] = true;
            names_[name] = v.names[name];
            f.add(kName);
            f.add(KeyboardView::kNameNumbers[name]);
            for (const char* text = v.names[name].data(); *text; text++) f.add((uint8_t)*text);
            return true;
        }
        return false;
    }

    struct ShownLoop {
        bool known = false;
        KeyboardView::Loop loop{};
        double position = 0.0;
        double atBeats = 0.0;
        int64_t atMicros = kLongAgo;
    };

    bool statesKnown_ = false;
    Pairs states_{};
    Pairs holds_{};
    std::array<std::array<uint16_t, kOutlineGroups>, KeyboardView::kLoops> outlinesTold_{};
    bool limiting_ = false;
    int64_t limitedAtMicros_ = kLongAgo;
    KeyboardPending pending_ = KeyboardPending::Nothing;
    uint8_t pendingLoop_ = 0;
    bool missingKnown_ = false;
    std::array<uint8_t, KeyboardView::kHeldPages> heldDialsMissing_{};
    uint64_t synthMissing_ = 0;
    uint8_t dialsWithAMove_ = 0;
    uint64_t synthWithAMove_ = 0;
    uint64_t synthKnown_ = 0;
    std::array<uint8_t, KeyboardView::kSynthValues> synth_{};
    template <size_t N>
    struct Turn {
        std::array<uint8_t, N> seen{};
        int64_t startedAt = kLongAgo, movedAt = kLongAgo;
        bool changedAtOnce = false;
        bool mayBeTold(const std::array<uint8_t, N>& now, int64_t at) {
            int moved = 0;
            for (size_t n = 0; n < N; n++) moved += seen[n] != now[n];
            if (moved) {
                const bool begins = at - movedAt > kTurnEndsMicros;
                if (begins) startedAt = at;
                changedAtOnce = begins && moved > kMoreThanATurn;
                movedAt = at;
                seen = now;
            }
            if (!changedAtOnce && at - movedAt < kTurnEndsMicros && at - startedAt < kLongTurnIsToldEveryMicros) return false;
            startedAt = at;
            return true;
        }
    };
    Turn<KeyboardView::kValues> valuesTurn_;
    Turn<KeyboardView::kSynthValues> synthTurn_;
    int synthTurnedLast_ = -1;
    std::array<char, KeyboardView::kLongestName + 1> synthText_{};
    int64_t synthTextAtMicros_ = kLongAgo;
    int64_t nextFrameAtMicros_ = kLongAgo;
    double beats_ = 0.0;
    int64_t beatsAtMicros_ = 0;
    int bpm10_ = 0;
    bool timeKnown_ = false;
    int64_t timeAtMicros_ = kLongAgo;
    double phrasePosition_ = 0.0;
    double phraseAtBeats_ = 0.0;
    int phraseBeats_ = 0;
    uint8_t flags_ = 0;
    uint8_t save_ = 0;
    std::array<ShownLoop, KeyboardView::kLoops> loops_{};
    int nextLoop_ = 0;
    bool holdKnown_ = false;
    KeyboardHold hold_ = KeyboardHold::Nothing;
    uint8_t heldLoop_ = 0;
    bool undoKnown_ = false;
    KeyboardUndo undo_ = KeyboardUndo::Nothing;
    uint8_t undoLoop_ = 0;
    uint32_t savedPlaces_ = 0;
    bool modesKnown_ = false;
    uint8_t gateMode_ = 0;
    uint8_t switches_ = 0;
    uint8_t sound_ = KeyboardView::kNoneChosen;
    uint8_t kit_ = KeyboardView::kNoneChosen;
    bool valuesKnown_ = false;
    std::array<uint8_t, KeyboardView::kValues> values_{};
    std::array<bool, KeyboardView::kNames> nameKnown_{};
    std::array<std::array<char, KeyboardView::kLongestName + 1>, KeyboardView::kNames> names_{};
};

}

#endif
