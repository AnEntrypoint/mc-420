#ifndef ALOOP_SELF_TEST_H
#define ALOOP_SELF_TEST_H

#include "controller_tables.h"
#include "midi_msg.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <iterator>
#include <mutex>
#include <string>
#include <utility>

namespace aloop {

struct SelfTestFacts {
    unsigned nowMs = 0;
    int64_t rawMicros = 0;
    uint64_t samplesPlayed = 0;
    double sampleRate = 48000.0;
    uint64_t missedBlocks = 0;
    float outPeak = 0.0f;
    bool poolLocked = false;
    uint32_t poolChunks = 0;
    uint32_t poolFreeChunks = 0;
    uint64_t poolRefusals = 0;
    bool linkRuns = false;
    int linkPeers = 0;
    bool drumsLoaded = false;
    bool somethingPlays = false;
    bool controllerIsThere = false;
    bool controllerHasTheFullGrid = false;
};

class SelfTest {
public:
    static constexpr unsigned kClockMs = 5000;
    static constexpr double kClockWithin = 500e-6;
    static constexpr unsigned kColourMs = 700;
    static constexpr unsigned kBeatEveryMs = 500;
    static constexpr unsigned kBeatHeldMs = 200;
    static constexpr int kBeats = 4;
    static constexpr int kBeatNote = 36;
    static constexpr float kAudible = 0.003f;
    static constexpr unsigned kAnswerWithinMs = 30000;
    static constexpr unsigned kTouchWithinMs = 10000;
    static constexpr std::array<uint8_t, 3> kColours{ 1, 3, 5 };

    void askToStart() { m_asked.store(Asked::Start, std::memory_order_release); }
    void askToStop() { m_asked.store(Asked::Stop, std::memory_order_release); }
    void answer(bool yes) { m_answer.store(yes ? 1 : 0, std::memory_order_release); }
    std::string says() const {
        const std::lock_guard<std::mutex> reading(m_sayingLock);
        return m_saying;
    }

    bool runs() const { return m_stage != Stage::Idle; }
    bool ownsTheLights() const { return m_stage == Stage::Lights; }

    bool takes(const MidiMsg& m) {
        if (!runs()) return false;
        const Kind kind = kindOf(m);
        if (kind != kindAskedFor()) {
            if (isPress(m)) finish("somebody played");
            return false;
        }
        m_touchedMs = m_nowMs;
        m_told = false;
        const size_t which = m.d1;
        if (m.type == kControlChange) m_released.set(which);
        else if (isPress(m)) m_down.set(which);
        else if (m_down.test(which)) m_released.set(which);
        return true;
    }

    template <typename Light, typename Beat>
    void poll(const SelfTestFacts& f, Light&& light, Beat&& beat) {
        const Asked asked = m_asked.load(std::memory_order_relaxed) == Asked::Nothing ? Asked::Nothing : m_asked.exchange(Asked::Nothing, std::memory_order_acquire);
        m_nowMs = f.nowMs;
        if (asked == Asked::Stop && runs()) finish("stopped");
        if (asked == Asked::Start && !runs()) begin(f);
        if (runs()) goOn(f, light, beat);
        if (m_beatDown && (m_stage != Stage::Sound || f.nowMs - m_beatMs >= kBeatHeldMs)) {
            beat(kBeatNote, false);
            m_beatDown = false;
        }
        if (!m_told) tell();
    }

private:
    enum class Asked : uint8_t { Nothing, Start, Stop };
    enum class Stage : uint8_t { Idle, Clock, Memory, Link, Lights, Pads, Buttons, Keys, Knobs, Sound, Done };
    enum class Kind : uint8_t { Other, Pad, Button, Key, Knob };
    enum class Result : uint8_t { NotTested, Good, Bad };
    static constexpr int kParts = (int)Stage::Done - 1;
    static constexpr const char* kPartNames[kParts] = { "clock", "memory", "link", "lights", "pads", "buttons", "keys", "knobs", "sound" };
    static constexpr const char* kResultNames[] = { "not tested", "good", "bad" };
    static constexpr int kButtonNotes[] = { 64, 65, 66, 67, 68, 69, 70, 71, 81, 82, 83, 84, 85, 86, 91, 93, 98 };
    static constexpr int kFirstKnobCc = 48;
    static constexpr int kLastKnobCc = 57;
    static constexpr int kKnobs = 8;
    static constexpr int kKeys = 25;

    struct Part {
        Result result = Result::NotTested;
        std::string found = "not reached";
    };

    static bool isPress(const MidiMsg& m) { return m.type == kControlChange || (m.type == kNoteOn && m.d2 > 0); }
    static bool isAButton(int note) {
        for (const int n : kButtonNotes) if (n == note) return true;
        return false;
    }
    static Kind kindOf(const MidiMsg& m) {
        const bool note = m.type == kNoteOn || m.type == kNoteOff;
        if (note && m.channel == kApcPadChannel && m.d1 < kApcPads) return Kind::Pad;
        if (note && m.channel == kApcPadChannel && isAButton(m.d1)) return Kind::Button;
        if (note && m.channel == kApcKeybedChannel) return Kind::Key;
        if (m.type == kControlChange && m.channel == kApcPadChannel && m.d1 >= kFirstKnobCc && m.d1 <= kLastKnobCc) return Kind::Knob;
        return Kind::Other;
    }
    Kind kindAskedFor() const {
        switch (m_stage) {
            case Stage::Pads: return Kind::Pad;
            case Stage::Buttons: return Kind::Button;
            case Stage::Keys: return Kind::Key;
            case Stage::Knobs: return Kind::Knob;
            default: return Kind::Other;
        }
    }
    int howMany() const {
        switch (m_stage) {
            case Stage::Pads: return kApcPads;
            case Stage::Buttons: return (int)std::size(kButtonNotes);
            case Stage::Keys: return kKeys;
            default: return kKnobs;
        }
    }
    const char* asks() const {
        switch (m_stage) {
            case Stage::Lights: return "Do all lights turn green, then red, then yellow?";
            case Stage::Pads: return "Press every pad once";
            case Stage::Buttons: return "Press every button once";
            case Stage::Keys: return "Press every key once";
            case Stage::Knobs: return "Turn every knob";
            case Stage::Sound: return m_beatsPlayed < kBeats ? "" : "Did you hear four beats?";
            default: return "";
        }
    }

    void begin(const SelfTestFacts& f) {
        m_parts.fill(Part{});
        if (f.somethingPlays) {
            for (Part& p : m_parts) p.found = "loops are there: clear them first";
            m_stage = Stage::Idle;
            m_wasRun = true;
            m_told = false;
            return;
        }
        m_wasRun = true;
        m_missedBefore = f.missedBlocks;
        m_refusalsBefore = f.poolRefusals;
        enter(Stage::Clock, f);
    }

    void enter(Stage stage, const SelfTestFacts& f) {
        m_stage = stage;
        m_sinceMs = m_touchedMs = f.nowMs;
        m_answer.store(-1, std::memory_order_relaxed);
        m_down.reset();
        m_released.reset();
        m_coloursShown = 0;
        m_beatsPlayed = 0;
        m_loudest = 0.0f;
        m_firstSample = f.samplesPlayed;
        m_firstMicros = f.rawMicros;
        m_told = false;
    }

    void settle(Result result, std::string found, const SelfTestFacts& f) {
        m_parts[(size_t)m_stage - 1] = Part{ result, std::move(found) };
        const Stage next = (Stage)((int)m_stage + 1);
        if (next == Stage::Done) finish("");
        else enter(next, f);
    }

    void finish(const char* why) {
        if (*why) for (int p = (int)m_stage - 1; p < kParts; p++) m_parts[(size_t)p] = Part{ Result::NotTested, why };
        m_lightsWereOurs = m_lightsWereOurs || m_stage == Stage::Lights;
        m_stage = Stage::Idle;
        m_told = false;
    }

    template <typename Light, typename Beat>
    void goOn(const SelfTestFacts& f, Light&& light, Beat&& beat) {
        const unsigned since = f.nowMs - m_sinceMs;
        const int answered = m_answer.load(std::memory_order_acquire);
        char found[160];
        switch (m_stage) {
            case Stage::Clock: {
                if (since < kClockMs) return;
                const double heard = (double)(f.samplesPlayed - m_firstSample) / f.sampleRate, passed = (double)(f.rawMicros - m_firstMicros) * 1e-6;
                const double off = passed > 0.0 ? heard / passed - 1.0 : -1.0;
                const uint64_t missed = f.missedBlocks - m_missedBefore;
                const double oneBlockApart = 2.0 * kBlock / f.sampleRate / std::max(passed, 1.0);
                std::snprintf(found, sizeof found, "%.2f s of sound in %.2f s, %llu blocks missed", heard, passed, (unsigned long long)missed);
                settle(missed == 0 && std::fabs(off) <= kClockWithin + oneBlockApart ? Result::Good : Result::Bad, found, f);
                return;
            }
            case Stage::Memory:
                std::snprintf(found, sizeof found, "%u of %u places for loops free, %s", f.poolFreeChunks, f.poolChunks, f.poolLocked ? "held in memory" : "not held in memory");
                settle(f.poolLocked && f.poolChunks > 0 && f.poolFreeChunks > 0 && f.poolRefusals == m_refusalsBefore ? Result::Good : Result::Bad, found, f);
                return;
            case Stage::Link:
                std::snprintf(found, sizeof found, f.linkPeers == 1 ? "%d other device" : "%d other devices", f.linkPeers);
                settle(!f.linkRuns ? Result::Bad : f.linkPeers > 0 ? Result::Good : Result::NotTested, !f.linkRuns ? "Link does not run" : f.linkPeers > 0 ? found : "no other device plays along", f);
                return;
            case Stage::Lights: {
                if (!f.controllerIsThere) { settle(Result::NotTested, "no controller is plugged in", f); return; }
                const unsigned shown = since / kColourMs + 1;
                if (shown != m_coloursShown) {
                    m_coloursShown = shown;
                    const uint8_t colour = kColours[(shown - 1) % kColours.size()];
                    for (int note = 0; note < kApcPads; note++) light(note, colour);
                    for (const int note : kButtonNotes) light(note, 1);
                }
                if (answered >= 0) settle(answered ? Result::Good : Result::Bad, answered ? "seen" : "not all lights turn", f);
                else if (since >= kAnswerWithinMs) settle(Result::NotTested, "nobody answered", f);
                if (m_stage != Stage::Lights) m_lightsWereOurs = true;
                return;
            }
            case Stage::Pads: case Stage::Buttons: case Stage::Keys: case Stage::Knobs: {
                if (!f.controllerIsThere) { settle(Result::NotTested, "no controller is plugged in", f); return; }
                const int answeredTouches = (int)m_released.count(), stuck = (int)(m_down & ~m_released).count();
                const bool all = f.controllerHasTheFullGrid && answeredTouches >= howMany();
                const bool over = f.nowMs - m_touchedMs >= kTouchWithinMs;
                if (!all && !over && answered < 0) return;
                if (answeredTouches == 0 && stuck == 0) { settle(Result::NotTested, "nothing was touched", f); return; }
                const bool known = f.controllerHasTheFullGrid;
                const std::string counted = std::to_string(answeredTouches) + (known ? " of " + std::to_string(howMany()) : std::string()) + " answered" + (stuck ? ", " + std::to_string(stuck) + " never let go" : std::string());
                settle(stuck == 0 && (all || !known) ? Result::Good : Result::Bad, counted + (known && !all ? missing() : std::string()), f);
                return;
            }
            case Stage::Sound:
                if (!f.drumsLoaded) { settle(Result::NotTested, "no drum kit is loaded", f); return; }
                m_loudest = std::max(m_loudest, f.outPeak);
                if (m_beatsPlayed < kBeats) {
                    if (since < (unsigned)m_beatsPlayed * kBeatEveryMs) return;
                    beat(kBeatNote, true);
                    m_beatDown = true;
                    m_beatMs = f.nowMs;
                    if (++m_beatsPlayed == kBeats) m_told = false;
                    return;
                }
                if (since < (unsigned)(kBeats + 1) * kBeatEveryMs) return;
                if (m_loudest < kAudible) settle(Result::Bad, "the output stayed silent", f);
                else if (answered >= 0) settle(answered ? Result::Good : Result::Bad, answered ? "heard" : "the output plays, but nobody hears it: look at the cable and the volume", f);
                else if (since >= kAnswerWithinMs) settle(Result::NotTested, "the output plays, nobody said whether it is heard", f);
                return;
            case Stage::Idle: case Stage::Done: return;
        }
    }

    std::string missing() const {
        std::string out;
        int told = 0;
        const auto tellOne = [&](const std::string& name) { out += (told++ ? ", " : ": missing ") + name; };
        if (m_stage == Stage::Pads) for (int n = 0; n < kApcPads && told < kMissingTold; n++) if (!m_released.test((size_t)n)) tellOne("row " + std::to_string(kApcPads / kPadsInARow - n / kPadsInARow) + " pad " + std::to_string(n % kPadsInARow + 1));
        if (m_stage == Stage::Buttons) for (const int n : kButtonNotes) if (told < kMissingTold && !m_released.test((size_t)n)) tellOne("button " + std::to_string(n));
        if (m_stage == Stage::Knobs) for (int k = 0; k < kKnobs; k++) if (!m_released.test((size_t)(kFirstKnobCc + k))) tellOne("knob " + std::to_string(k + 1));
        return out;
    }

    void tell() {
        const std::unique_lock<std::mutex> writing(m_sayingLock, std::try_to_lock);
        if (!writing.owns_lock()) return;
        const char* const ask = asks();
        m_saying = std::string("{\"state\":\"") + (runs() ? (*ask ? "asks" : "running") : m_wasRun ? "done" : "idle") + "\",\"ask\":\"" + ask + "\",\"parts\":[";
        for (int p = 0; m_wasRun && p < kParts; p++) {
            const Part& part = m_parts[(size_t)p];
            m_saying += std::string(p ? "," : "") + "{\"name\":\"" + kPartNames[p] + "\",\"result\":\"" + kResultNames[(int)part.result] + "\",\"found\":\"" + part.found + "\"}";
        }
        m_saying += "]}";
        m_told = true;
    }

public:
    bool gaveTheLightsBack() {
        const bool gave = m_lightsWereOurs && !ownsTheLights();
        if (gave) m_lightsWereOurs = false;
        return gave;
    }

private:
    static constexpr int kApcPads = 40;
    static constexpr int kPadsInARow = 8;
    static constexpr int kMissingTold = 8;
    static constexpr int kBlock = 128;

    std::atomic<Asked> m_asked{ Asked::Nothing };
    std::atomic<int> m_answer{ -1 };
    mutable std::mutex m_sayingLock;
    std::string m_saying = "{\"state\":\"idle\",\"ask\":\"\",\"parts\":[]}";
    std::array<Part, kParts> m_parts;
    Stage m_stage = Stage::Idle;
    bool m_told = true;
    bool m_wasRun = false;
    bool m_lightsWereOurs = false;
    bool m_beatDown = false;
    unsigned m_beatMs = 0, m_nowMs = 0, m_sinceMs = 0, m_touchedMs = 0, m_coloursShown = 0;
    int m_beatsPlayed = 0;
    float m_loudest = 0.0f;
    uint64_t m_firstSample = 0, m_missedBefore = 0, m_refusalsBefore = 0;
    int64_t m_firstMicros = 0;
    std::bitset<128> m_down, m_released;
};

inline SelfTest& selfTest() {
    static SelfTest one;
    return one;
}

}

#endif
