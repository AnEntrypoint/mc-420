#ifndef ALOOP_PLAY_MODE_H
#define ALOOP_PLAY_MODE_H

#include "../dsp/note_pattern.h"

#include <cstdint>

namespace aloop {

constexpr int kApcPlayModePadNote = 30;
constexpr int kApcParametersPadNote = 38;
constexpr unsigned kPlayDoubleTapMs = 400;
constexpr float kPlayPositionLightBeats = 0.25f;

class DoubleTap {
public:
    bool press(unsigned nowMs) {
        const bool second = m_armed && nowMs - m_lastMs <= kPlayDoubleTapMs;
        m_armed = !second;
        m_lastMs = nowMs;
        return second;
    }
    void forget() { m_armed = false; }

private:
    unsigned m_lastMs = 0;
    bool m_armed = false;
};

enum class PlayLight : uint8_t { Off, Red, Yellow, Green, RedBlink, YellowBlink, GreenBlink };

struct PatternView {
    bool exists = false;
    bool stopped = false;
    float beat = 0.0f;
};

enum class PlayModePress : uint8_t { Resume, Change };
enum class ParametersPress : uint8_t { TogglePage, Clear };

class PlayControls {
public:
    PlayMode mode() const { return m_mode; }
    bool dialsOnPage() const { return m_page; }
    void releaseDials() { m_page = false; }

    PlayModePress pressMode(bool patternStopped) {
        if (patternStopped) return PlayModePress::Resume;
        m_mode = m_mode == PlayMode::Free ? PlayMode::Repeat : m_mode == PlayMode::Repeat ? PlayMode::Sequence : PlayMode::Free;
        return PlayModePress::Change;
    }

    ParametersPress pressParameters(unsigned nowMs) {
        if (m_parametersTap.press(nowMs)) {
            m_page = m_pageBeforeTap;
            return ParametersPress::Clear;
        }
        m_pageBeforeTap = m_page;
        m_page = !m_page;
        return ParametersPress::TogglePage;
    }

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
    bool m_pageBeforeTap = false;
    DoubleTap m_parametersTap;
};

}
#endif
