#ifndef ALOOP_PLAY_MODE_H
#define ALOOP_PLAY_MODE_H

#include "../dsp/note_pattern.h"

#include <climits>
#include <cstdint>

namespace aloop {

constexpr int kApcPlayModePadNote = 30;
constexpr int kApcParametersPadNote = 38;
constexpr unsigned kPlayDoubleTapMs = 400;
constexpr float kPlayPositionLightBeats = 0.25f;

class DeliberateDoubleTap {
public:
    void press(unsigned nowMs) {
        if (completedBy(nowMs)) m_owed = true;
        m_taps = m_taps > 0 && nowMs - m_lastMs <= kPlayDoubleTapMs ? m_taps + 1 : 1;
        m_lastMs = nowMs;
    }
    bool due(unsigned nowMs) {
        if (completedBy(nowMs)) {
            m_taps = 0;
            m_owed = false;
            return true;
        }
        const bool owed = m_owed;
        m_owed = false;
        return owed;
    }
    unsigned msUntilDue(unsigned nowMs) const {
        if (m_owed) return 0;
        if (m_taps != 2) return UINT_MAX;
        const unsigned since = nowMs - m_lastMs;
        return since <= kPlayDoubleTapMs ? kPlayDoubleTapMs + 1 - since : 0;
    }
    void forget() {
        m_taps = 0;
        m_owed = false;
    }

private:
    bool completedBy(unsigned nowMs) const { return m_taps == 2 && nowMs - m_lastMs > kPlayDoubleTapMs; }

    unsigned m_lastMs = 0;
    int m_taps = 0;
    bool m_owed = false;
};

enum class PlayLight : uint8_t { Off, Red, Yellow, Green, RedBlink, YellowBlink, GreenBlink };

struct PatternView {
    bool exists = false;
    bool stopped = false;
    float beat = 0.0f;
};

enum class PlayModePress : uint8_t { Resume, Change };

class PlayControls {
public:
    PlayMode mode() const { return m_mode; }
    bool dialsOnPage() const { return m_page; }
    void releaseDials() { m_page = false; }
    void returnTo(PlayMode mode) { m_mode = mode; }
    void showDials(bool onPage) { m_page = onPage; }

    PlayModePress pressMode(bool patternStopped) {
        if (patternStopped) return PlayModePress::Resume;
        m_mode = m_mode == PlayMode::Free ? PlayMode::Repeat : m_mode == PlayMode::Repeat ? PlayMode::Sequence : PlayMode::Free;
        return PlayModePress::Change;
    }

    void pressParameters(unsigned nowMs) {
        m_parametersTap.press(nowMs);
        m_page = !m_page;
    }
    bool parametersClearDue(unsigned nowMs) { return m_parametersTap.due(nowMs); }
    unsigned msUntilParametersClear(unsigned nowMs) const { return m_parametersTap.msUntilDue(nowMs); }
    void forgetParametersTaps() { m_parametersTap.forget(); }

    int page(bool patternExists) const {
        if (m_mode == PlayMode::Repeat) return kArpPage;
        return m_mode == PlayMode::Sequence || patternExists ? kSequencePage : kArpPage;
    }

    PlayLight modeLight(const PatternView& p) const {
        const bool blink = p.exists && p.stopped;
        switch (m_mode) {
            case PlayMode::Repeat: return blink ? PlayLight::YellowBlink : PlayLight::Yellow;
            case PlayMode::Sequence: return blink ? PlayLight::GreenBlink : PlayLight::Green;
            case PlayMode::Free: break;
        }
        return blink ? PlayLight::RedBlink : PlayLight::Red;
    }

    PlayLight parametersLight(const PatternView& p) const {
        const PlayLight rest = m_page ? PlayLight::Yellow : PlayLight::Off;
        if (!p.exists || p.stopped) return rest;
        const int beat = (int)p.beat;
        if (p.beat - (float)beat >= kPlayPositionLightBeats) return rest;
        return beat == 0 ? PlayLight::Red : beat % 4 == 0 ? PlayLight::Green : rest;
    }

private:
    PlayMode m_mode = PlayMode::Free;
    bool m_page = false;
    DeliberateDoubleTap m_parametersTap;
};

}
#endif
