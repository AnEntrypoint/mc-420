#ifndef ALOOP_PLAY_PADS_H
#define ALOOP_PLAY_PADS_H

#include "play_mode.h"
#include "../dsp/note_sequencer.h"

#include <array>
#include <bitset>
#include <climits>
#include <cstdint>
#include <vector>

namespace aloop {

class PlayPads {
public:
    static constexpr int kStates = 10;
    static constexpr unsigned kSoundReplayMs = 5;
    static constexpr unsigned kHandoverMs = 2;

    void attach(NoteSequencer* sequencer) { m_sequencer = sequencer; }

    bool keyDown(int note, int velocity, bool targetSounds) {
        if (!m_sequencer || !targetSounds || m_controls.mode() == PlayMode::Free || !m_sequencer->keyDown(note, velocity)) return false;
        m_routed.set((size_t)note);
        return true;
    }
    bool keyUp(int note) {
        if (!m_routed.test((size_t)note)) return false;
        m_routed.reset((size_t)note);
        m_sequencer->keyUp(note);
        return true;
    }

    void pressMode() {
        if (!m_sequencer) return;
        if (m_controls.pressMode(view().stopped) == PlayModePress::Resume) m_sequencer->resume();
        else m_sequencer->setMode(m_controls.mode());
    }
    void pressParameters() {
        if (m_sequencer) m_controls.pressParameters();
    }
    bool emptyPattern() {
        const bool nothingToEmpty = m_storing == 0 && m_loading < 0 && !hasPattern() && m_dial == defaultDials();
        if (!m_sequencer || m_clearAfterSnapshot || nothingToEmpty) return false;
        clearKeepingUndo();
        return true;
    }
    unsigned msUntilParametersClear(unsigned nowMs) const { return m_controls.msUntilParametersClear(nowMs); }
    void returnTo(PlayMode mode) {
        if (!m_sequencer || m_controls.mode() == mode) return;
        m_controls.returnTo(mode);
        m_sequencer->setMode(mode);
    }
    void showDials(bool onPage) { m_controls.showDials(onPage); }
    void forgetParametersTaps() { m_controls.forgetParametersTaps(); }
    bool hasClearedPattern() const { return m_hasCleared; }
    bool restoreClearedPattern() {
        if (!m_hasCleared || !m_sequencer) return false;
        m_hasCleared = false;
        setLivePattern(m_state[(size_t)kCleared]);
        return true;
    }
    void forgetClearedPattern() { m_hasCleared = false; }
    void resumePattern() { if (m_sequencer) m_sequencer->resume(); }
    bool turnDial(int dial, float v01) {
        if (!m_controls.dialsOnPage() || !m_sequencer) return false;
        const int page = m_controls.page(hasPattern());
        m_dial[page][dial] = v01;
        m_sequencer->moveDial(playLane(page, dial), v01);
        return true;
    }
    void turnDialHeld(int dial, float v01) {
        if (!m_sequencer) return;
        const int page = m_controls.page(hasPattern());
        m_dial[page][dial] = v01;
        m_sequencer->moveDial(playLane(page, dial), v01);
    }
    float dialValue(int dial) const { return m_dial[m_controls.page(hasPattern())][dial]; }
    void soundDialTurned(int lane, float v01) {
        if (m_sequencer && m_controls.mode() == PlayMode::Sequence) m_sequencer->moveDial(lane, v01);
    }
    void releaseDials() { m_controls.releaseDials(); }
    void stopPattern() { if (m_sequencer) m_sequencer->stop(); }

    bool hasPattern() const { return m_sequencer && m_sequencer->publishedNotes() + m_sequencer->publishedPoints() > 0; }

    void storeState(int slot) {
        if (!valid(slot) || !m_sequencer) return;
        if (m_loading >= 0) {
            m_state[(size_t)slot] = m_state[(size_t)m_loading];
            return;
        }
        takeWaitingSnapshot();
        m_storing |= 1u << slot;
        m_sequencer->requestSnapshot();
    }
    void loadState(int slot) {
        if (valid(slot) && m_sequencer) m_loading = slot;
    }
    void clearState(int slot) {
        if (!valid(slot)) return;
        m_storing &= ~(1u << slot);
        resetPattern(m_state[(size_t)slot]);
    }
    const NotePattern& statePattern(int slot) const { return m_state[(size_t)slot]; }
    void setStatePattern(int slot, const NotePattern& pattern) {
        if (!valid(slot)) return;
        m_storing &= ~(1u << slot);
        m_state[(size_t)slot] = pattern;
    }

    void setLivePattern(const NotePattern& pattern) {
        m_state[(size_t)kIncoming] = pattern;
        if (m_sequencer) m_loading = kIncoming;
    }

    void requestLivePattern() {
        if (!m_sequencer) return;
        m_liveReady = false;
        if (m_loading >= 0) {
            m_live[0] = m_state[(size_t)m_loading];
            m_liveReady = true;
            return;
        }
        takeWaitingSnapshot();
        m_storing |= kLiveBit;
        m_sequencer->requestSnapshot();
    }
    bool takeLivePattern(NotePattern& out) {
        if (!m_liveReady) return false;
        out = m_live[0];
        m_liveReady = false;
        return true;
    }

    template <typename ApplySoundDial>
    void follow(ApplySoundDial apply) {
        if (!m_sequencer) return;
        if (m_storing != 0 && !takeWaitingSnapshot()) m_sequencer->requestSnapshot();
        if (m_storing == 0 && m_loading >= 0 && m_sequencer->loadPattern(m_state[(size_t)m_loading])) {
            for (int page = 0; page < kPlayPages; page++)
                for (int d = 0; d < kPlayDials; d++) m_dial[page][d] = unpackUnit(m_state[(size_t)m_loading].dial[page][d]);
            m_loading = -1;
        }
        int lane;
        float v01;
        while (m_sequencer->nextSoundPoint(lane, v01)) apply(lane, v01);
    }
    unsigned msUntilNextFollow() const {
        if (m_sequencer && m_sequencer->wakesFollower()) return UINT_MAX;
        if (m_storing != 0 || m_loading >= 0) return kHandoverMs;
        return m_sequencer && m_sequencer->replaysSoundDials() ? kSoundReplayMs : UINT_MAX;
    }

    PatternView view() const {
        if (!m_sequencer) return {};
        return PatternView{ hasPattern(), m_sequencer->publishedStopped(), m_sequencer->publishedBeat() };
    }
    bool patternRuns() const { const PatternView v = view(); return v.exists && !v.stopped; }
    PlayLight modeLight() const { return m_controls.modeLight(view()); }
    PlayLight parametersLight() const { return m_controls.parametersLight(view()); }
    PlayMode mode() const { return m_controls.mode(); }
    bool dialsOnPage() const { return m_controls.dialsOnPage(); }

private:
    static constexpr uint32_t kLiveBit = 1u << kStates;
    static constexpr uint32_t kClearedBit = 1u << (kStates + 1);
    static constexpr int kIncoming = kStates;
    static constexpr int kCleared = kStates + 1;
    static bool valid(int slot) { return slot >= 0 && slot < kStates; }
    static std::vector<NotePattern> emptyStates() {
        std::vector<NotePattern> states((size_t)kStates + 2);
        for (NotePattern& p : states) resetPattern(p);
        return states;
    }
    bool takeWaitingSnapshot() {
        if (m_storing == 0 || !m_sequencer->takeSnapshot(m_taken[0])) return false;
        for (int slot = 0; slot < kStates; slot++) if (m_storing & (1u << slot)) m_state[(size_t)slot] = m_taken[0];
        if (m_storing & kLiveBit) {
            m_live[0] = m_taken[0];
            m_liveReady = true;
        }
        if (m_storing & kClearedBit) m_state[(size_t)kCleared] = m_taken[0];
        m_storing = 0;
        if (m_clearAfterSnapshot) {
            m_clearAfterSnapshot = false;
            clearSequencer();
        }
        return true;
    }
    void clearSequencer() {
        m_sequencer->clear();
        m_dial = defaultDials();
        m_hasCleared = true;
    }
    static std::array<std::array<float, kPlayDials>, kPlayPages> defaultDials() {
        std::array<std::array<float, kPlayDials>, kPlayPages> d{};
        for (int page = 0; page < kPlayPages; page++)
            for (int i = 0; i < kPlayDials; i++) d[page][i] = kPlayDialDefaults[page][i];
        return d;
    }
    void clearKeepingUndo() {
        m_hasCleared = false;
        if (m_loading >= 0) {
            m_state[(size_t)kCleared] = m_state[(size_t)m_loading];
            m_loading = -1;
            clearSequencer();
            return;
        }
        takeWaitingSnapshot();
        m_storing |= kClearedBit;
        m_clearAfterSnapshot = true;
        m_sequencer->requestSnapshot();
    }

    NoteSequencer* m_sequencer = nullptr;
    PlayControls m_controls;
    std::bitset<128> m_routed;
    std::vector<NotePattern> m_state = emptyStates();
    std::vector<NotePattern> m_taken = std::vector<NotePattern>(1);
    std::vector<NotePattern> m_live = std::vector<NotePattern>(1);
    bool m_liveReady = false;
    bool m_clearAfterSnapshot = false;
    bool m_hasCleared = false;
    uint32_t m_storing = 0;
    std::array<std::array<float, kPlayDials>, kPlayPages> m_dial = defaultDials();
    int m_loading = -1;
};

}
#endif
