#include "apc_leds.h"
#include "apc_grid.h"

namespace aloop {

uint8_t ApcLeds::gridColor(int row, int col, unsigned now_ms, const ApcGrid& grid, const float* looperLevels, int beat) const {
    static constexpr float kLooperLevelYellowThreshold = 1500.0f / 32768.0f;
    static constexpr float kLooperLevelRedThreshold = 8000.0f / 32768.0f;
    int looper = gridLooperIndex(row, col);
    if (looper >= 0 && grid.shelfLight(row * kApcCols + col) != ApcGrid::ShelfLight::NotOfTheShelf) return shelfColor(grid.shelfLight(row * kApcCols + col), grid.shapeOnThePad(row * kApcCols + col));
    if (looper >= 0) {
        if (grid.looperFinishing(looper))   return beat < 0 ? kLedGreenBlink : beat % 2 == 0 ? kLedRed : kLedGreen;
        if (grid.looperRecording(looper))   return kLedRedBlink;
        if (grid.shiftHeld() && grid.bringsBack(looper)) return kLedGreenBlink;
        if (!grid.looperHasContent(looper)) return kLedOff;
        if (grid.eraseIsNear(looper))       return kLedRed;
        if (grid.landingIsChosen() && grid.looperPlaysAfterTheLanding(looper) != grid.looperPlaying(looper)) return grid.looperPlaying(looper) ? kLedYellow : kLedGreenBlink;
        if (grid.looperPlaying(looper)) {
            if (!grid.shiftHeld()) return kLedGreen;
            float level = looperLevels ? looperLevels[looper] : 0.0f;
            if (level >= kLooperLevelRedThreshold)    return kLedRed;
            if (level >= kLooperLevelYellowThreshold) return kLedYellow;
            return kLedGreen;
        }
        return kLedYellowBlink;
    }
    int preset = gridPresetIndex(row, col);
    if (preset >= 0 && preset == grid.loadingPerformance()) return kLedYellowBlink;
    if (preset >= 0 && preset == grid.armedPerformance(now_ms)) return kLedGreenBlink;
    if (preset >= 0 && preset == grid.presetOfTheLanding()) return kLedGreenBlink;
    if (preset >= 0 && grid.shiftHeld()) return grid.savedPerformances() >> preset & 1u ? kLedYellow : kLedOff;
    if (preset >= 0) {
        switch (presetLedColor(grid.presetLight(preset))) {
            case PresetLedColor::Red:    return kLedRed;
            case PresetLedColor::Yellow: return kLedYellow;
            case PresetLedColor::Green:  return kLedGreen;
            case PresetLedColor::GreenBlink: return kLedGreenBlink;
            case PresetLedColor::Off:    break;
        }
        return kLedOff;
    }
    return kLedOff;
}

}
