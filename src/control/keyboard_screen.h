#ifndef ALOOP_KEYBOARD_SCREEN_H
#define ALOOP_KEYBOARD_SCREEN_H

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace aloop {

enum class KeyboardLoop : uint8_t { Empty, Records, Finishing, Plays, Muted };
enum class KeyboardHold : uint8_t { Nothing, ErasesLoop, ClearsAll };
enum class KeyboardUndo : uint8_t { Nothing, LoopErase, ClearAll, Other };

struct KeyboardView {
    static constexpr int kLoops = 20;
    static constexpr int kValues = 11;
    static constexpr int kFirstStationDial = 40;
    static constexpr int kStationDials = 8;
    static constexpr int kFirstPadName = 16;
    static constexpr int kDialPageName = 32;
    static constexpr int kPadPageName = 33;
    static constexpr int kSoundName = 34;
    static constexpr int kNames = kFirstStationDial + kStationDials;
    static constexpr size_t kLongestName = 10;
    enum Flag : uint8_t { kTempoValid = 1, kBeatShared = 2, kKoFollows = 4, kKoRuns = 8, kKoHasOurClock = 16 };

    struct Loop {
        KeyboardLoop state = KeyboardLoop::Empty;
        uint8_t volume = 0;
        uint8_t loudness = 0;
        double beats = 0.0;
        double position = 0.0;
        bool operator==(const Loop& o) const { return state == o.state && volume == o.volume && (int)(beats * 64.0) == (int)(o.beats * 64.0); }
    };

    uint8_t flags = 0;
    double bpm = 0.0;
    int phraseBeats = 0;
    double phrasePosition = 0.0;
    uint8_t save = 0;
    uint32_t savedPlaces = 0;
    std::array<Loop, kLoops> loops{};
    std::array<uint8_t, kNames> values{};
    std::array<std::array<char, kLongestName + 1>, kNames> names{};
    static constexpr bool isNamed(int slot) { return slot < kValues || (slot >= kFirstPadName && slot <= kSoundName) || slot >= kFirstStationDial; }
    KeyboardHold hold = KeyboardHold::Nothing;
    uint8_t heldLoop = 0;
    int64_t heldMicros = 0;
    int64_t holdNeedsMicros = 0;
    KeyboardUndo undo = KeyboardUndo::Nothing;
    uint8_t undoLoop = 0;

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
    static constexpr int64_t kValuesRestMicros = 40000;
    static constexpr int64_t kMetersRestMicros = 200000;
    static constexpr int kIntervalsPerFrame = 2;
    static constexpr size_t kLargestFrame = 28;

    void forget() { *this = KeyboardScreen(); }
    int64_t nextFrameAtMicros() const { return nextFrameAtMicros_; }

    template <class Send>
    int64_t serve(const KeyboardView& view, bool everything, int64_t nowMicros, int64_t intervalMicros, Send&& send) {
        if (nowMicros < nextFrameAtMicros_) return nextFrameAtMicros_;
        Frame frame;
        if (!next(view, everything, nowMicros, frame)) return nowMicros + kLookAgainMicros;
        frame.add(0xF7);
        send(frame.bytes, frame.size);
        return nextFrameAtMicros_ = nowMicros + intervalMicros * kIntervalsPerFrame;
    }

private:
    static constexpr int64_t kLookAgainMicros = 50000;
    static constexpr int64_t kLongAgo = INT64_MIN / 2;
    enum Type : uint8_t { kTime = 0x10, kLoop, kName, kValuesType, kHold, kUndo, kMeters, kSavedPlaces = 0x18 };

    struct Frame {
        uint8_t bytes[kLargestFrame] = { 0xF0, 0x7D, 0x4D, 0x34, 1 };
        size_t size = 5;
        void add(uint8_t b) { if (size < sizeof bytes) bytes[size++] = b; }
        void add14(int64_t v) {
            const int whole = (int)std::clamp<int64_t>(v, 0, 16383);
            add((uint8_t)(whole & 127));
            add((uint8_t)(whole >> 7));
        }
    };

    static double wrapped(double beats, double length) {
        if (length <= 0.0) return beats;
        const double rest = std::fmod(beats, length);
        return rest < 0.0 ? rest + length : rest;
    }
    static bool isOff(double shown, double real, double length) {
        double off = std::fabs(shown - real);
        if (length > 0.0) off = std::min(off, std::fabs(length - off));
        return off > kMayBeOffBeats;
    }

    double keyboardBeats(int64_t at) const { return beats_ + (double)(at - beatsAtMicros_) * (double)bpm10_ / 600e6; }

    bool next(const KeyboardView& v, bool everything, int64_t now, Frame& f) {
        if (!timeKnown_) return timeChanged(v, now, f);
        if (holdChanged(v, f) || loopChanged(v, now, LoopNews::State, f) || timeChanged(v, now, f) || loopChanged(v, now, LoopNews::Place, f) || undoChanged(v, f) || savedPlacesChanged(v, f)) return true;
        if (everything && (valuesChanged(v, now, f) || nameChanged(v, f))) return true;
        return loopChanged(v, now, LoopNews::Volume, f) || (everything && metersChanged(v, now, f));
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

    enum class LoopNews : uint8_t { State, Place, Volume };
    bool loopChanged(const KeyboardView& v, int64_t now, LoopNews news, Frame& f) {
        for (int turn = 0; turn < KeyboardView::kLoops; turn++) {
            const int n = (nextLoop_ + turn) % KeyboardView::kLoops;
            const KeyboardView::Loop& loop = v.loops[(size_t)n];
            ShownLoop& shown = loops_[(size_t)n];
            const bool runs = loop.state != KeyboardLoop::Empty && (loop.beats > 0.0 || loop.state == KeyboardLoop::Records);
            const double shownAt = wrapped(shown.position + keyboardBeats(now) - shown.atBeats, loop.beats);
            const bool newState = !shown.known || shown.loop.state != loop.state;
            const bool differs = !(shown.loop == loop) && now - shown.atMicros >= kVolumeRestsMicros;
            const bool drifted = runs && bpm10_ > 0 && now - shown.atMicros >= kPositionRestsMicros && isOff(shownAt, loop.position, loop.beats);
            const bool newLength = shown.loop.beats != loop.beats && differs;
            if (!(news == LoopNews::State ? newState : news == LoopNews::Place ? drifted || newLength : differs)) continue;
            shown = { true, loop, loop.position, keyboardBeats(now), now };
            nextLoop_ = (n + 1) % KeyboardView::kLoops;
            f.add(kLoop);
            f.add((uint8_t)n);
            f.add((uint8_t)loop.state);
            f.add(loop.volume);
            f.add14((int64_t)(loop.beats * 64.0));
            f.add14(runs ? (int64_t)(loop.position * 64.0) : 0);
            return true;
        }
        return false;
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

    bool valuesChanged(const KeyboardView& v, int64_t now, Frame& f) {
        if (now - valuesAtMicros_ < kValuesRestMicros) return false;
        return valueChanged(v, 0, KeyboardView::kValues, valuesKnown_, now, f) || valueChanged(v, KeyboardView::kFirstStationDial, KeyboardView::kStationDials, stationValuesKnown_, now, f);
    }

    bool valueChanged(const KeyboardView& v, int from, int count, bool& known, int64_t now, Frame& f) {
        int first = from, last = from + count - 1;
        while (first <= last && known && values_[(size_t)first] == v.values[(size_t)first]) first++;
        while (last > first && known && values_[(size_t)last] == v.values[(size_t)last]) last--;
        if (first > last) return false;
        f.add(kValuesType);
        f.add((uint8_t)first);
        for (int slot = first; slot <= last; slot++) f.add(values_[(size_t)slot] = v.values[(size_t)slot]);
        valuesAtMicros_ = now;
        known = true;
        return true;
    }

    bool nameChanged(const KeyboardView& v, Frame& f) {
        for (size_t slot = 0; slot < v.names.size(); slot++) {
            if (!KeyboardView::isNamed((int)slot) || (nameKnown_[slot] && names_[slot] == v.names[slot])) continue;
            nameKnown_[slot] = true;
            names_[slot] = v.names[slot];
            f.add(kName);
            f.add((uint8_t)slot);
            for (const char* text = v.names[slot].data(); *text; text++) f.add((uint8_t)*text);
            return true;
        }
        return false;
    }

    bool metersChanged(const KeyboardView& v, int64_t now, Frame& f) {
        if (now - metersAtMicros_ < kMetersRestMicros) return false;
        std::array<uint8_t, KeyboardView::kLoops / 2> pairs;
        for (size_t p = 0; p < pairs.size(); p++) pairs[p] = (uint8_t)((v.loops[2 * p].loudness & 7) | (v.loops[2 * p + 1].loudness & 7) << 3);
        if (metersKnown_ && pairs == meters_) return false;
        size_t first = 0, last = pairs.size() - 1;
        while (metersKnown_ && first < last && pairs[first] == meters_[first]) first++;
        while (metersKnown_ && last > first && pairs[last] == meters_[last]) last--;
        f.add(kMeters);
        f.add((uint8_t)(2 * first));
        for (size_t p = first; p <= last; p++) f.add(pairs[p]);
        meters_ = pairs;
        metersKnown_ = true;
        metersAtMicros_ = now;
        return true;
    }

    struct ShownLoop {
        bool known = false;
        KeyboardView::Loop loop{};
        double position = 0.0;
        double atBeats = 0.0;
        int64_t atMicros = kLongAgo;
    };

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
    bool valuesKnown_ = false;
    int64_t valuesAtMicros_ = kLongAgo;
    bool stationValuesKnown_ = false;
    std::array<uint8_t, KeyboardView::kNames> values_{};
    std::array<bool, KeyboardView::kNames> nameKnown_{};
    std::array<std::array<char, KeyboardView::kLongestName + 1>, KeyboardView::kNames> names_{};
    bool metersKnown_ = false;
    int64_t metersAtMicros_ = kLongAgo;
    std::array<uint8_t, KeyboardView::kLoops / 2> meters_{};
};

}

#endif
