#ifndef ALOOP_DISPLAY_BEAT_LINE_H
#define ALOOP_DISPLAY_BEAT_LINE_H

#include "status.h"

#include <algorithm>
#include <cmath>

namespace aloop {

constexpr double kEdgeRoundingUs = 50.0;
constexpr int kLinkMetronomeBeats = 4;

struct BeatLine {
    static constexpr double kNever = 1e300;
    static constexpr double kPulseLongestUs = 120000.0;
    static constexpr double kPulseShareOfBeat = 0.25;

    int beats = 0;
    double beatsPerUs = 0.0;
    double anchorBeat = 0.0;
    double anchorHeardUs = 0.0;

    bool running() const { return beats > 0 && beatsPerUs > 0.0; }
    double beatAt(double heardUs) const { return anchorBeat + (heardUs - anchorHeardUs) * beatsPerUs; }
    double heardAt(double beat) const { return anchorHeardUs + (beat - anchorBeat) / beatsPerUs; }
    double pulseBeats() const { return std::min(kPulseShareOfBeat, kPulseLongestUs * beatsPerUs); }

    double nextEdgeAfter(double heardUs) const {
        if (!running()) return kNever;
        const double whole = std::floor(beatAt(heardUs));
        const double pulseEnd = heardAt(whole + pulseBeats());
        return pulseEnd > heardUs ? pulseEnd : heardAt(whole + 1.0);
    }
};

inline BeatLine beatLineOf(const AudioThread::Telemetry& t, int sampleRate, double nowUs) {
    BeatLine line;
    if (t.recordedBeats >= 1.0f) {
        line.beats = (int)std::lround(t.recordedBeats);
        line.anchorBeat = std::max(0.0f, t.masterPhaseBeats);
        line.anchorHeardUs = t.blockOutputUs > 0.0 ? t.blockOutputUs : nowUs;
        const double samplesPerBeat = (double)t.masterLenSamples / (double)t.recordedBeats;
        if (t.bpm > 1.0) line.beatsPerUs = t.bpm / 60e6;
        else if (samplesPerBeat > 0.0 && sampleRate > 0) line.beatsPerUs = (double)sampleRate / samplesPerBeat * 1e-6;
    } else if (t.linkPeers > 0 && t.beatMarkValid && t.beatMarkMsToNext + t.beatMarkLateMs > 0.0) {
        const double beatMs = t.beatMarkMsToNext + t.beatMarkLateMs;
        line.beats = kLinkMetronomeBeats;
        line.beatsPerUs = 1e-3 / beatMs;
        line.anchorBeat = (double)(std::max(0, t.beatMarkIndex) % kLinkMetronomeBeats) + t.beatMarkLateMs / beatMs;
        line.anchorHeardUs = nowUs;
    }
    return line;
}

inline bool beatIsShown(const DisplayStatus& s, const AudioThread::Telemetry& t) {
    if (s.transport == Transport::Recording) return t.recordedBeats >= 1.0f;
    return s.transport == Transport::Playing || t.linkPeers > 0;
}

inline void restOffTheBeat(DisplayStatus& s) {
    s.beat = 0;
    s.phrase01 = 0.0f;
    s.pulse = false;
}

inline void takeBeat(DisplayStatus& shown, const DisplayStatus& from) {
    shown.phraseBeats = from.phraseBeats;
    shown.beat = from.beat;
    shown.phrase01 = from.phrase01;
    shown.pulse = from.pulse;
    shown.blink = from.blink;
}

inline void keepSlowParts(DisplayStatus& s, const DisplayStatus& shown) {
    s.inLevel = shown.inLevel;
    s.outLevel = shown.outLevel;
    s.cpuPct = shown.cpuPct;
    s.poolFreePct = shown.poolFreePct;
    for (int i = 0; i < DisplayStatus::kLoopers; i++) {
        s.loopers[i].level = shown.loopers[i].level;
        s.loopers[i].progress = shown.loopers[i].progress;
    }
    if (s.beat == shown.beat && s.phraseBeats == shown.phraseBeats) s.phrase01 = shown.phrase01;
}

inline void placeOnBeatLine(DisplayStatus& s, const AudioThread::Telemetry& t, const BeatLine& line, int sampleRate, double heardUs) {
    if (!line.running()) return;
    const double beat = line.beatAt(heardUs + kEdgeRoundingUs);
    const double whole = std::floor(beat);
    const int wrapped = (int)(((int64_t)whole % line.beats + line.beats) % line.beats);
    const double shownFraction = s.transport == Transport::Playing || s.transport == Transport::Recording ? beat - whole : 0.0;
    s.phraseBeats = line.beats;
    s.beat = wrapped + 1;
    s.phrase01 = (float)(((double)wrapped + shownFraction) / (double)line.beats);
    s.pulse = beat - whole < line.pulseBeats();
    s.blink = s.pulse;
    if (t.blockOutputUs <= 0.0) return;
    const double samplesSinceSnapshot = (heardUs - t.blockOutputUs) * 1e-6 * (double)sampleRate * (double)t.effSpeed;
    for (int i = 0; i < DisplayStatus::kLoopers; i++) {
        LooperCell& cell = s.loopers[i];
        const double wrap = t.looperWrapLen[i];
        if (cell.state != LooperState::Playing || wrap <= 1.0) continue;
        const double at = std::fmod((double)t.looperReadPos[i] + samplesSinceSnapshot, wrap);
        cell.progress = (float)((at < 0.0 ? at + wrap : at) / wrap);
    }
}

}

#endif
