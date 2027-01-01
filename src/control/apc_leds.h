#ifndef ALOOP_APC_LEDS_H
#define ALOOP_APC_LEDS_H

#include <climits>
#include <cstdint>
#include <array>
#include "apc_grid.h"
#include "../storage/performance_store.h"

namespace aloop {

enum ApcLedVel : uint8_t {
    kLedOff         = 0,
    kLedGreen       = 1,
    kLedGreenBlink  = 2,
    kLedRed         = 3,
    kLedRedBlink    = 4,
    kLedYellow      = 5,
    kLedYellowBlink = 6,
};

constexpr int kApcLiveLedNote = 0x40;
constexpr int kApcBtnSampleRec = 65;
constexpr int kApcBtnDrumRec   = 66;
constexpr unsigned kSaveBlinkCycleMs = 1000;
constexpr int kSaveBlinkSteps = 8;
constexpr unsigned kSaveResultMs = 3000;
constexpr unsigned kSaveFailedBlinkMs = 125;

constexpr uint8_t saveRunningLight(unsigned now_ms, int permille) {
    const int step = permille * kSaveBlinkSteps / 1000;
    const int litSteps = step < 1 ? 1 : step > kSaveBlinkSteps - 1 ? kSaveBlinkSteps - 1 : step;
    return (now_ms % kSaveBlinkCycleMs) * (unsigned)kSaveBlinkSteps < (unsigned)litSteps * kSaveBlinkCycleMs ? kLedRed : kLedOff;
}

constexpr uint8_t saveFailedLight(unsigned now_ms) { return now_ms / kSaveFailedBlinkMs % 2 ? kLedOff : kLedRed; }

constexpr unsigned kApcBeatFlashMs = 100;
constexpr int64_t kBeatPadBlackGapUs = 15000;
struct MetronomeState {
    uint8_t flash;
    uint8_t background;
};

constexpr int kMetronomeCycleBeats = 16;
constexpr MetronomeState kMetronomeStates[kMetronomeCycleBeats] = {
    {kLedRed,   kLedOff},
    {kLedRed,   kLedOff},
    {kLedRed,   kLedOff},
    {kLedRed,   kLedOff},
    {kLedRed,   kLedGreen},
    {kLedRed,   kLedGreen},
    {kLedRed,   kLedGreen},
    {kLedRed,   kLedGreen},
    {kLedRed,   kLedYellow},
    {kLedRed,   kLedYellow},
    {kLedRed,   kLedYellow},
    {kLedRed,   kLedYellow},
    {kLedGreen, kLedRed},
    {kLedGreen, kLedRed},
    {kLedGreen, kLedRed},
    {kLedGreen, kLedRed},
};

constexpr MetronomeState metronomeStateFor(int linkBeat) {
    const int phase = ((linkBeat % kMetronomeCycleBeats) + kMetronomeCycleBeats) % kMetronomeCycleBeats;
    return kMetronomeStates[phase];
}

struct BeatPadClock {
    bool live = false;
    double bpm = 0.0;
    int beatIndex = 0;
    int64_t nowMicros = 0;
    int64_t beatStartMicros = 0;
    int64_t beatLenMicros = 0;
    int64_t leadMicros = 0;
    int64_t blackGapUs = kBeatPadBlackGapUs;
};

constexpr int beatPadIndex(int n) {
    return ((n % kMetronomeCycleBeats) + kMetronomeCycleBeats) % kMetronomeCycleBeats;
}

constexpr bool beatPadNeedsGap(int nextIdx, int litIdx) {
    return kMetronomeStates[nextIdx].flash == kMetronomeStates[litIdx].background;
}

struct BeatPadPhase {
    int litIndex;
    int64_t sinceFlashUs;
    int64_t untilNextFlashUs;
};

inline BeatPadPhase beatPadPhase(const BeatPadClock& c) {
    const int64_t firstFlashUs = c.beatStartMicros - c.leadMicros;
    const int64_t offsetUs = c.nowMicros - firstFlashUs;
    const int64_t beats = offsetUs >= 0
        ? offsetUs / c.beatLenMicros
        : -((-offsetUs + c.beatLenMicros - 1) / c.beatLenMicros);
    const int64_t lastFlashUs = firstFlashUs + beats * c.beatLenMicros;
    return BeatPadPhase{ beatPadIndex(c.beatIndex + static_cast<int>(beats)),
                         c.nowMicros - lastFlashUs,
                         lastFlashUs + c.beatLenMicros - c.nowMicros };
}

inline uint8_t beatPadVelocity(const BeatPadClock& c) {
    const BeatPadPhase p = beatPadPhase(c);
    if (p.untilNextFlashUs <= c.blackGapUs && beatPadNeedsGap(beatPadIndex(p.litIndex + 1), p.litIndex)) {
        return kLedOff;
    }
    if (p.sinceFlashUs < static_cast<int64_t>(kApcBeatFlashMs) * 1000) return kMetronomeStates[p.litIndex].flash;
    return kMetronomeStates[p.litIndex].background;
}

inline int64_t beatPadNextChangeMicros(const BeatPadClock& c) {
    const BeatPadPhase p = beatPadPhase(c);
    const int64_t nextFlashUs = c.nowMicros + p.untilNextFlashUs;
    int64_t next = nextFlashUs;
    const int64_t gapStartUs = nextFlashUs - c.blackGapUs;
    if (c.blackGapUs > 0 && gapStartUs > c.nowMicros && gapStartUs < next) next = gapStartUs;
    const int64_t flashEndUs = c.nowMicros - p.sinceFlashUs + static_cast<int64_t>(kApcBeatFlashMs) * 1000;
    if (flashEndUs > c.nowMicros && flashEndUs < next) next = flashEndUs;
    return next;
}

constexpr uint8_t playLedColor(PlayLight light) {
    switch (light) {
        case PlayLight::Red:         return kLedRed;
        case PlayLight::Yellow:      return kLedYellow;
        case PlayLight::Green:       return kLedGreen;
        case PlayLight::RedBlink:    return kLedRedBlink;
        case PlayLight::YellowBlink: return kLedYellowBlink;
        case PlayLight::GreenBlink:  return kLedGreenBlink;
        case PlayLight::Off:         break;
    }
    return kLedOff;
}

constexpr uint8_t nextLengthLight(double beats, int padsUpTheColumn) {
    constexpr double kLongestWithoutBlink = 32.0;
    if (beats > kLongestWithoutBlink) return kLedRedBlink;
    return beats > (double)(4 << padsUpTheColumn) ? kLedRed : kLedOff;
}

class ApcLeds {
public:
    template <typename WriteFn>
    void refresh(unsigned now_ms, const ApcGrid& grid, bool liveEngaged, WriteFn&& write, const float* looperLevels = nullptr, const BeatPadClock& clock = BeatPadClock{}, const SaveStatus& save = SaveStatus{}, bool samplePrepped = false, bool drumsLoaded = false) {
        drewLastRefresh_ = false;
        if (!bootMs_) bootMs_ = now_ms ? now_ms : 1;
        if (now_ms - bootMs_ < kBootDelayMs) return;

        if (save.state != lastSave_.state || save.attempts != lastSave_.attempts) {
            const bool failed = save.state == PerformanceSave::Failed;
            saveResultUntil_ = 0;
            if (failed || save.state == PerformanceSave::Done) {
                clipFlashReleaseAt_ = now_ms + kClipFlashMs;
                clipFlashIsError_ = failed;
                saveResultUntil_ = now_ms + kSaveResultMs;
            }
            lastSave_ = save;
        }
        if (grid.failedLoads() != failedLoads_) {
            failedLoads_ = grid.failedLoads();
            clipFlashReleaseAt_ = now_ms + kClipFlashMs;
            clipFlashIsError_ = true;
        }
        if (saveResultUntil_ != 0 && (int)(now_ms - saveResultUntil_) >= 0) saveResultUntil_ = 0;
        bool clipFlashActive = clipFlashReleaseAt_ != 0 && now_ms < clipFlashReleaseAt_;
        if (clipFlashReleaseAt_ != 0 && now_ms >= clipFlashReleaseAt_) clipFlashReleaseAt_ = 0;

        if (now_ms - lastMs_ < kRefreshMs) return;
        lastMs_ = now_ms;
        drewLastRefresh_ = true;
        sendCoalesced(kApcBtnRec, saveLight(now_ms, save), write);

        if (clipFlashActive) {
            uint8_t flashColor = clipFlashIsError_ ? kLedRed : kLedGreen;
            for (int row = 0; row < kApcRows; row++) {
                for (int col = 0; col < kApcCols; col++) {
                    sendCoalesced(row * kApcCols + col, flashColor, write);
                }
            }
            return;
        }

        for (int row = 0; row < kApcRows; row++) {
            for (int col = 0; col < kApcCols; col++) {
                int note = row * kApcCols + col;
                if (isBeatPadNote(note) || isInputRoutePadNote(note) || note == kApcQuantModePadNote
                    || note == kApcPlayModePadNote || note == kApcParametersPadNote) continue;
                sendCoalesced(note, gridColor(row, col, now_ms, grid, looperLevels, clock.live ? beatPadPhase(clock).litIndex : -1), write);
            }
        }
        drawBeatPads(grid, clock, write);
        drawInputRoutePads(grid, write);
        sendCoalesced(kApcQuantModePadNote, grid.quantAllBeats() ? kLedYellow : kLedGreen, write);
        sendCoalesced(kApcPlayModePadNote, playLedColor(grid.play().modeLight()), write);
        sendCoalesced(kApcParametersPadNote, playLedColor(grid.parametersPadLight(parametersPadTurn(now_ms, clock))), write);
        sendCoalesced(kApcPadAutomation, radioLight_ >= 0 ? (uint8_t)radioLight_ :
                                      (uint8_t)(grid.automationIsHeld() ? kLedYellow :
                                                grid.liveIsAutomated() ? kLedGreen : kLedOff), write);
        sendCoalesced(kApcBtnPlay, grid.shiftHeld() && grid.undoAvailable() ? kLedGreen : kLedOff, write);
        sendCoalesced(kApcLiveLedNote,
            grid.isAway(Hold::Live) ? kLedYellow :
            grid.keysMultiMode() ? kLedYellowBlink :
            liveEngaged          ? 127 :
                                    kLedOff,
            write);
        {
            bool flash = grid.bankFlashActive();
            FxBank which = grid.bankFlashWhich();
            sendCoalesced(kApcBtnDubFx,    (flash && which == FxBank::Dub)    ? kLedGreen : kLedOff, write);
            sendCoalesced(kApcBtnBuild, grid.stationSounds(FxBank::Build) || grid.buildRuns() || (flash && which == FxBank::Build) ? kLedGreen : kLedOff, write);
            sendCoalesced(kApcBtnCloud,    grid.stationSounds(FxBank::Cloud) || (flash && which == FxBank::Cloud) ? kLedGreen : kLedOff, write);
        }
        sendCoalesced(kApcBtnSampleRec, samplePrepped ? kLedGreen : kLedOff, write);
        sendCoalesced(kApcBtnDrumRec,   grid.isAway(Hold::Drum) ? kLedYellow : drumsLoaded ? kLedGreen : kLedOff, write);
    }

    void invalidate() { cacheValid_.fill(false); }

    void showRadioLight(int velocity) { radioLight_ = velocity; }

    bool drewLastRefresh() const { return drewLastRefresh_; }

    unsigned msUntilNextRefresh(unsigned now_ms) const {
        if (!bootMs_) return 0;
        const unsigned sinceBoot = now_ms - bootMs_;
        if (sinceBoot < kBootDelayMs) return kBootDelayMs - sinceBoot;
        const unsigned sinceDraw = now_ms - lastMs_;
        return sinceDraw < kRefreshMs ? kRefreshMs - sinceDraw : 0;
    }

    bool saveLightMoves() const { return lastSave_.running() || saveResultUntil_ != 0; }

    unsigned msUntilClipFlashEnds(unsigned now_ms) const {
        if (clipFlashReleaseAt_ == 0) return UINT_MAX;
        return msUntilPendingDeadline(clipFlashReleaseAt_, now_ms);
    }

    template <typename WriteFn>
    void refreshBeatPads(unsigned now_ms, const ApcGrid& grid, const BeatPadClock& clock, WriteFn&& write) {
        if (!bootMs_) bootMs_ = now_ms ? now_ms : 1;
        if (now_ms - bootMs_ < kBootDelayMs) return;
        if (clipFlashReleaseAt_ != 0 && now_ms < clipFlashReleaseAt_) return;
        drawBeatPads(grid, clock, write);
    }

    unsigned msUntilParametersPadTurns(unsigned now_ms, const ApcGrid& grid, const BeatPadClock& clock) const {
        if (!grid.parametersPadTakesTurns()) return UINT_MAX;
        if (!clock.live) return kHalfBeatWithoutClockMs - now_ms % kHalfBeatWithoutClockMs;
        const BeatPadPhase p = beatPadPhase(clock);
        const int64_t halfUs = clock.beatLenMicros / 2;
        const int64_t untilUs = p.sinceFlashUs < halfUs ? halfUs - p.sinceFlashUs : p.untilNextFlashUs;
        return (unsigned)(untilUs / 1000) + 1;
    }

private:
    static constexpr unsigned kHalfBeatWithoutClockMs = 250;
    unsigned parametersPadTurn(unsigned now_ms, const BeatPadClock& clock) {
        int half = (int)(now_ms / kHalfBeatWithoutClockMs);
        if (clock.live) {
            const BeatPadPhase p = beatPadPhase(clock);
            half = p.litIndex * 2 + (p.sinceFlashUs * 2 >= clock.beatLenMicros ? 1 : 0);
        }
        if (half != lastHalfBeat_) {
            lastHalfBeat_ = half;
            parametersPadTurn_ = (parametersPadTurn_ + 1) % 6;
        }
        return parametersPadTurn_;
    }
    int lastHalfBeat_ = -1;
    unsigned parametersPadTurn_ = 0;
    static constexpr unsigned kBootDelayMs = 2000;
    static constexpr unsigned kRefreshMs = 33;
    static constexpr unsigned kClipFlashMs = 1200;

    unsigned bootMs_ = 0;
    unsigned lastMs_ = 0;
    std::array<uint8_t, 128> cache_{};
    std::array<bool, 128> cacheValid_{};
    SaveStatus lastSave_;
    unsigned failedLoads_ = 0;
    unsigned saveResultUntil_ = 0;
    unsigned clipFlashReleaseAt_ = 0;
    bool clipFlashIsError_ = false;
    bool drewLastRefresh_ = false;
    int radioLight_ = -1;

    uint8_t saveLight(unsigned now_ms, const SaveStatus& save) const {
        if (save.running()) return saveRunningLight(now_ms, save.permille);
        if (saveResultUntil_ == 0) return kLedOff;
        return save.state == PerformanceSave::Failed ? saveFailedLight(now_ms) : (uint8_t)kLedRed;
    }

    static uint8_t buildLight(double barsLeft, int pad) {
        constexpr double kLitWhileMoreThan[] = { 0.0, 4.0, 8.0 };
        if (barsLeft <= 1.0) return kLedRedBlink;
        return barsLeft > kLitWhileMoreThan[pad] ? kLedRed : kLedOff;
    }

    static uint8_t shelfColor(ApcGrid::ShelfLight light, int shape = 0) {
        constexpr uint8_t kLightOfShape[kSoundShapes] = { kLedGreen, kLedRed, kLedGreenBlink, kLedRedBlink };
        return light == ApcGrid::ShelfLight::Chosen ? kLightOfShape[shape] : light == ApcGrid::ShelfLight::There ? (uint8_t)kLedYellow : (uint8_t)kLedOff;
    }

    static bool isBeatPadNote(int note) {
        for (int g = 0; g < 4; g++) if (note == kApcBeatPadNotes[g]) return true;
        return false;
    }

    static bool isInputRoutePadNote(int note) {
        for (int c = 0; c < kApcInputRouteCount; c++) if (note == kApcInputRoutePadNotes[c]) return true;
        return false;
    }

    template <typename WriteFn>
    void drawInputRoutePads(const ApcGrid& grid, WriteFn&& write) {
        for (int c = 0; c < kApcInputRouteCount; c++) {
            sendCoalesced(kApcInputRoutePadNotes[c],
                          grid.inputRecordable(c) ? kLedGreen : kLedYellow, write);
        }
    }

    template <typename WriteFn>
    void drawBeatPads(const ApcGrid& grid, const BeatPadClock& clock, WriteFn&& write) {
        for (int g = 0; g < 4; g++) {
            uint8_t color = kLedOff;
            if (g == 0 && clock.live) color = beatPadVelocity(clock);
            if (g > 0 && grid.nextLengthBeats() > 0.0) color = nextLengthLight(grid.nextLengthBeats(), g - 1);
            else if (g > 0 && grid.buildRuns()) color = buildLight(grid.buildBarsLeft(), g - 1);
            else if (g > 0 && grid.buildLengthsAreOffered()) color = kLedYellow;
            else if (grid.shuffleMode() == g + 1 && color == kLedOff) color = kLedGreen;
            if (const ApcGrid::ShelfLight shelf = grid.shelfLight(kApcBeatPadNotes[g]); shelf != ApcGrid::ShelfLight::NotOfTheShelf) color = shelfColor(shelf);
            sendCoalesced(kApcBeatPadNotes[g], color, write);
        }
    }

    template <typename WriteFn>
    void sendCoalesced(int note, uint8_t velocity, WriteFn&& write) {
        if (cacheValid_[note] && cache_[note] == velocity) return;
        if (write(note, velocity)) { cache_[note] = velocity; cacheValid_[note] = true; }
    }

    uint8_t gridColor(int row, int col, unsigned now_ms, const ApcGrid& grid, const float* looperLevels, int beat) const;
};

}
#endif
