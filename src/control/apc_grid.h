#ifndef ALOOP_APC_GRID_H
#define ALOOP_APC_GRID_H

#include <array>
#include <bitset>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include "press_times.h"
#include "midi.h"
#include "midi_msg.h"
#include "preset_buttons.h"
#include "performance_buttons.h"
#include "input_routing.h"
#include "key_harmony.h"
#include "play_pads.h"
#include "second_tap.h"
#include "played_dials.h"
#include "loop_moves.h"
#include "loop_strip.h"
#include "moves_journal.h"
#include "sound_shelf.h"
#include "../dsp/note_pattern.h"
#include "tap_tempo.h"
#include "loop_holds.h"
#include "../dsp/input_level.h"
#include "automation.h"
#include "landing.h"
#include "momentary_dials.h"
#include "../dsp/loop_balance.h"
#include "../dsp/sampler/sampler.h"
#include "../dsp/surge_synth.h"
#include "../dsp/synth_patch.h"
#include "sampler_sound.h"
#include "../storage/performance_store.h"

namespace aloop {

class AudioThread;
class Lv2Host;
class LinkBridge;

constexpr int kApcRows = 5;
constexpr int kApcCols = 8;
constexpr int kLooperCount = 20;
constexpr int kPresetCount = kPresetButtonSlots;
constexpr int kTransposeVoices = 6;
constexpr unsigned kHoldEraseMs = pressTime(1000);
constexpr unsigned kLoopEraseMs = pressTime(2000);
constexpr unsigned kRadioLoopEraseMs = pressTime(2400);
constexpr int64_t kHandRestsMicros = pressTime(400000);
constexpr unsigned kLiveTapMs = pressTime(350);
constexpr unsigned kStillDrummingMs = pressTime(500);
constexpr unsigned kDrumsComeFirstMs = pressTime(200);
constexpr unsigned kNoSecondThoughtMs = pressTime(500);
constexpr unsigned kEraseShownMs = pressTime(1000);
constexpr int kBlockSize  = 64;
constexpr int kMaxLoopSamples = 48000 * 60 - 244;
constexpr int kApcBtnShift = 0x62;
constexpr int kApcBtnRec = 0x5D;
constexpr int kApcReceiverTransportNote = 87;
constexpr int kApcUndoNote = 94;
constexpr int kApcPunchNote = 95;
constexpr int kApcStopOrPlayNote = 96;
constexpr int kApcNextStationNote = 97;
constexpr int kApcTapTempoNote = 88;
constexpr int kApcBtnStopAll = 0x51;
constexpr int kApcBtnPlay = 0x5B;
constexpr int kApcPadAutomation = 7;
constexpr int kApcBeatPadNotes[4] = { 15, 23, 31, 39 };
constexpr int kApcInputRoutePadNotes[2] = { 14, 22 };
constexpr int kApcInputRouteCount = 2;
constexpr int kApcQuantModePadNote = 6;
constexpr const char* kQuantAllBeatsParam = "cmd/quant_all_beats";
constexpr const char* kKeyHarmonyParam = "cmd/key_harmony";
constexpr const char* kBarsToTheDropParam = "cmd/bars_to_the_drop";

inline std::string runStateFile(const char* name) {
    const char* dir = std::getenv("ALOOP_RUN_DIR");
    return std::string(dir ? dir : "/run/aloop") + "/" + name;
}

inline bool loadQuantAllBeats() {
    FILE* f = fopen(runStateFile("quant_mode").c_str(), "r");
    if (!f) return false;
    int c = fgetc(f);
    fclose(f);
    return c == '1';
}

inline void storeQuantAllBeats(bool allBeats) {
    const std::string path = runStateFile("quant_mode");
    FILE* f = fopen(path.c_str(), "w");
    if (!f) {
        fprintf(stderr, "[quant] could not persist the quant mode to %s\n", path.c_str());
        return;
    }
    fputs(allBeats ? "1\n" : "0\n", f);
    fclose(f);
}

inline const char* inputRecordableParamName(int input) {
    return input == 0 ? "cmd/input1_recordable" : "cmd/input2_recordable";
}

inline bool loadSustainLatch() {
    FILE* f = fopen(runStateFile("sustain_latch").c_str(), "r");
    if (!f) return true;
    int c = fgetc(f);
    fclose(f);
    return c != '0';
}

inline bool* inputRecordableDefaults() {
    static bool d[kApcInputRouteCount] = { true, true };
    return d;
}

inline void loadInputRecordable(bool* out) {
    loadInputModes(out, kApcInputRouteCount, inputRecordableDefaults(), ko2DeviceMatchConfig(), audioDeviceConfig(), runStateFile("input_modes").c_str());
}

inline bool inputRecordableAtBoot(int c) {
    bool v[kApcInputRouteCount];
    loadInputRecordable(v);
    return v[c];
}

inline void storeInputRecordable(const bool* recordable) {
    FILE* f = fopen(runStateFile("input_modes").c_str(), "w");
    if (!f) {
        fprintf(stderr, "[input] could not persist the input modes to /run/aloop/input_modes\n");
        return;
    }
    for (int c = 0; c < kApcInputRouteCount; c++) fputc(recordable[c] ? '1' : '0', f);
    fputc('\n', f);
    fclose(f);
}

inline void storeSustainLatch(bool latched) {
    FILE* f = fopen(runStateFile("sustain_latch").c_str(), "w");
    if (!f) {
        fprintf(stderr, "[sustain] could not persist the latch to /run/aloop/sustain_latch\n");
        return;
    }
    fputs(latched ? "1\n" : "0\n", f);
    fclose(f);
}

enum class FxBank : uint8_t { Dub = 0, Build = 1, Cloud = 2 };
constexpr int kEffectKeys = 8;
constexpr int kApcFirstDrumKey = 48;
constexpr int kNoKeys = -1;
constexpr int kApcBtnDubFx    = 67;
constexpr int kApcBtnBuild = 68;
constexpr int kApcBtnCloud   = 69;
constexpr int kFxKnobCount = kSoundDials;
constexpr int kFxKnobCcNumbers[kFxKnobCount] = { 48, 49, 50, 51, 54, 55, 57, 53 };
constexpr uint8_t kApcKey25LpSlopeKnobCc = 53;
constexpr float relativeKnobValue(float v, uint8_t d2) {
    const int delta = d2 < 64 ? (int)d2 : (int)d2 - 128;
    const float r = v + (float)delta / 127.0f;
    return r < 0.0f ? 0.0f : (r > 1.0f ? 1.0f : r);
}
constexpr float takeoverKnobValue(float held, int lastRaw, uint8_t data2) {
    const float now = (float)data2 / 127.0f;
    if (lastRaw < 0) return now;
    const float last = (float)lastRaw / 127.0f;
    float v = held;
    if (now > last) v += (now - last) * (1.0f - held) / (1.0f - last > 1e-3f ? 1.0f - last : 1e-3f);
    else if (now < last) v -= (last - now) * held / (last > 1e-3f ? last : 1e-3f);
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}
constexpr int kFaderTop = 127 << 7;
constexpr int kFaderUnseenMove = 48 << 7;
constexpr bool faderWasFollowed(int last, int now) {
    const int moved = now > last ? now - last : last - now;
    return last >= 0 && (moved <= kFaderUnseenMove || now <= 0 || now >= kFaderTop);
}
constexpr float faderTakeover(float held, int last, int now) {
    if (now <= 0) return 0.0f;
    if (now >= kFaderTop) return 1.0f;
    if (last < 0) return (float)now / (float)kFaderTop;
    const float room = now > last ? (float)(kFaderTop - last) : (float)last;
    const float share = room > 0.0f ? (float)(now > last ? now - last : last - now) / room : 0.0f;
    return now > last ? held + (1.0f - held) * share : held * (1.0f - share);
}
constexpr float kFormantDialCentre = 64.0f / 127.0f;
constexpr float kFormantStepsAroundZero = 1.5f;
constexpr float kFormantStepsToTheEnd = 63.0f;
constexpr float kFormantOctaves = 1.5f;
constexpr float formantAtDial(float v01) {
    const float steps = (v01 - kFormantDialCentre) * 127.0f;
    const float beyond = (steps < 0.0f ? -steps : steps) - kFormantStepsAroundZero;
    if (beyond <= 0.0f) return 0.0f;
    const float octaves = beyond / (kFormantStepsToTheEnd - kFormantStepsAroundZero) * kFormantOctaves;
    const float held = octaves < kFormantOctaves ? octaves : kFormantOctaves;
    return steps < 0.0f ? -held : held;
}
constexpr float dialAtFormant(float octaves) {
    if (octaves == 0.0f) return kFormantDialCentre;
    const float away = (octaves < 0.0f ? -octaves : octaves) / kFormantOctaves * (kFormantStepsToTheEnd - kFormantStepsAroundZero) + kFormantStepsAroundZero;
    const float dial = kFormantDialCentre + (octaves < 0.0f ? -away : away) / 127.0f;
    return dial < 0.0f ? 0.0f : dial > 1.0f ? 1.0f : dial;
}
constexpr float kPitchDialSemitones = 12.0f;
constexpr float kPitchDialCentre = 0.5f;
constexpr float semitonesAtDial(float v01) {
    const float away = (v01 - kPitchDialCentre) * 2.0f * kPitchDialSemitones;
    return away < 0.0f ? -(float)(int)(0.5f - away) : (float)(int)(away + 0.5f);
}
constexpr float dialAtSemitones(float semitones) { return kPitchDialCentre + semitones / (2.0f * kPitchDialSemitones); }
constexpr int kGranPitchContinuousSprayMode = 0;

enum class SynthFader : uint8_t { Level, Length };
constexpr int kSynthFaders = 2;
constexpr size_t kSynthTextRoom = 11;

enum class FxKnobKind : uint8_t { FaustZone, Semitones, Lv2Control, SamplerAttackMs, SamplerReleaseMs,
                                   SamplerGranPatchWeight, Unused,
                                   SamplerAmpDecayMs, SamplerAmpSustain,
                                   SamplerFilterAttackMs, SamplerFilterDecayMs,
                                   SamplerFilterSustain, SamplerFilterReleaseMs };
struct FxKnobTarget {
    FxKnobKind kind;
    const char* name;
    float scale = 1.0f;
};

inline int gridLooperIndex(int row, int col) {
    if (row < 0 || row >= kApcRows) return -1;
    if (col < 2 || col > 5) return -1;
    int idx = row * 4 + (col - 2);
    return (idx >= 0 && idx < kLooperCount) ? idx : -1;
}
constexpr int kApcLooperNote(int looper) { return (looper / 4) * kApcCols + 2 + looper % 4; }
inline int gridPresetIndex(int row, int col) {
    if (row < 0 || row >= kApcRows) return -1;
    if (col < 0 || col > 1) return -1;
    int idx = row * 2 + col;
    return (idx >= 0 && idx < kPresetCount) ? idx : -1;
}

struct GridTelemetry {
    const float* looperWriteIdx;
    const float* looperStateFlags;
    const float* looperWrapLen;
    float latencyBiasSamples;
    const float* looperReadPos = nullptr;
    int64_t atMicros = 0;
};

int readRuntimeLatencyTrim();

constexpr int kDeadlineStaleMs = 100;

inline unsigned msUntilPendingDeadline(unsigned deadline, unsigned now_ms) {
    const int left = (int)(deadline - now_ms);
    if (left < -kDeadlineStaleMs) return UINT_MAX;
    return left > 0 ? (unsigned)left : 0;
}

class ApcGrid {
public:
    using SynthMoves = LoopMoves<1, 2 * kFxKnobCount, kLooperCount>;
    using StripMoves = LoopMoves<kLooperCount, kLoopValues, kLooperCount>;
    static_assert(kLoopsWithValues == kLooperCount);
    static void bindAll(ParamStore& ps);

    void onPadPress(int note, unsigned now_ms, ParamStore& ps, class LinkBridge* link = nullptr, class AudioThread* audio = nullptr);
    void onPadRelease(int note, unsigned now_ms, ParamStore& ps, class LinkBridge* link = nullptr, class AudioThread* audio = nullptr);
    void pollHolds(unsigned now_ms, const GridTelemetry& telemetry, ParamStore& ps, class LinkBridge* link = nullptr, class AudioThread* audio = nullptr);
    void abandonGestures(unsigned now_ms);
    bool undoAvailable() const { return m_undoAvailable; }
    enum class Undoable : uint8_t { Nothing, LoopErase, ClearAll, Other, Take };
    Undoable newestUndo(bool withTakes = false) const;
    int finishedTake() const { return m_finishedTake; }
    bool bringsBack(int looper) const { return looper >= 0 && (m_padsToBringBack >> looper & 1u); }
    bool eraseIsNear(int looper) const { return m_eraseIsNear[looper]; }
    double nextLengthBeats() const { return m_nextLengthBeats; }
    int erasedLooper() const { return m_erasedLoop.looper; }
    int touchedLooper() const { return m_touchedLooper; }
    float allLoopsVolume() const { return m_balance.known() ? m_balance.allLoops : 1.0f; }
    struct EraseHold { int looper = -1; unsigned heldMs = 0; unsigned needsMs = 0; };
    EraseHold eraseHold(unsigned now_ms) const;
    int armedPerformance(unsigned now_ms) const { return m_performanceButtons.armed(now_ms); }
    void followInputRoutes(ParamStore& ps);
    unsigned msUntilNextDeadline(unsigned now_ms) const;
    bool changesWithoutInput() const;

    void onModWheel(uint8_t data2, ParamStore& ps);
    void onAbsolutePitch(uint8_t data2, ParamStore& ps);
    void onSynthModulation(uint8_t data2);
    void onTapTempo(int64_t pressMicros, LinkBridge* link);
    void wholeTempoLowBits(uint8_t low) { m_wholeTempoLowBits = low; }
    void onWholeTempo(uint8_t high, LinkBridge* link);

    void onLiveEngageToggle(ParamStore& ps);
    void onLivePress(unsigned now_ms, ParamStore& ps);
    void onLiveRelease(unsigned now_ms, ParamStore& ps);
    const HoldRow* heldRow() const;
    uint32_t automationTargets() const { return m_automation.targets(); }
    const Automation& automation() const { return m_automation; }
    bool automationIsHeld() const { return m_automation.isHeld(); }
    bool liveIsAutomated() const { return m_automation.liveIsOn(); }
    void storeLoopLanes(int looper, std::vector<StoredLane>& out) const;
    void bringLoopLanes(const std::vector<StoredLane>& lanes, ParamStore& ps);
    StoredMoves storedMoves() const;
    void onSynthGesture(ParamStore& ps);
    enum class ShelfLight : uint8_t { NotOfTheShelf, Dark, There, Chosen };
    std::optional<Hold> shelfInHand() const;
    int shelfFamily() const { return m_shelfFamily; }
    int kitFamily() const { return m_kitFamily; }
    int familyInHand(Hold hold) const { return hold == Hold::Live ? m_shelfFamily : m_kitFamily; }
    ShelfLight shelfLight(int note) const;
    ShelfPlace chosenSound() const;
    ShelfPlace chosenKit() const { return soundShelf().kitThatPlays(); }
    void chooseSound(ShelfPlace p, ParamStore& ps);
    void chooseKit(ShelfPlace p);
    void nextShape(ParamStore& ps);
    int shapeOnThePad(int note) const;
    int soundShape() const { return m_synth ? m_synth->shape() : 0; }
    const char* soundShapeName() const { return m_synth ? m_synth->shapeName() : ""; }
    uint32_t loopsInHand() const;
    float heldMoveAt(int dial, float place01) const;
    bool heldDialRepeats(int dial) const;
    float loopValue(int looper, LoopValue v, const ParamStore& ps) const;
    int heldDialTurnedLast() const { return m_momentary.lastTurned(); }
    float heldDialRest(int dial, const ParamStore& ps) const { return heldRow() ? MomentaryDials::restOf(*heldRow(), dial, ps) : 0.0f; }
    bool isAway(Hold held) const { return m_momentary.isAway(held); }
    void onSustainPedal(bool down, ParamStore& ps, Sampler* sampler);
    void applySustainLatch(ParamStore& ps);
    bool liveEngaged() const { return m_liveEngaged; }
    bool keysMultiMode() const { return m_keysMode == KeysMode::MultiKey; }

    void onKeybedNoteOn(int note, int vel, ParamStore& ps, Sampler* sampler);
    void onKeybedNoteOff(int note, ParamStore& ps, Sampler* sampler);
    MidiMsg whatTheKeyMeans(const MidiMsg& pressed, unsigned now_ms);
    void playMoment(int key, bool down, ParamStore& ps, class Lv2Host* homeFx);
    void chooseHarmony(int key, ParamStore& ps);

    void onSamplerBtn65Press(Sampler* sampler);
    void onSamplerBtn65Release(Sampler* sampler);
    void onKeysTakeOnTrial(Sampler* sampler);
    void onKeysTakeKept(Sampler* sampler);
    void onSamplerBtn66Press(unsigned now_ms, Sampler* sampler);
    void onSamplerBtn66Release(unsigned now_ms, Sampler* sampler);
    bool drumRecordMode() const { return m_drumRecordMode; }

    void onStopImmediate(unsigned now_ms, ParamStore& ps, class LinkBridge* link = nullptr, class AudioThread* audio = nullptr);

    void onClearAll(unsigned now_ms, bool held, ParamStore& ps, class LinkBridge* link = nullptr, class AudioThread* audio = nullptr);

    enum Holder : int { kOwnButtonHolds, kStopAllHolds, kMomentHolds, kHolders };
    float heldTempo() const;
    static constexpr double kBpmPerStep = 0.1;
    double tempoOf(class LinkBridge* link) const;
    void onSpeedButton(int note, bool down, unsigned now_ms);
    void onRepeatButton(int note, bool down, unsigned now_ms, ParamStore& ps);
    void onMicrorepeatOn(int note, ParamStore& ps, int holder = kOwnButtonHolds);
    void onMicrorepeatOff(int note, ParamStore& ps, int holder = kOwnButtonHolds);

    void onShiftPress(ParamStore& ps);
    void onShiftRelease(ParamStore& ps);
    bool shiftHeld() const { return m_shift; }
    void onTouchedLoopVolume(uint8_t data2, ParamStore& ps);
    void onAllLoopsVolume(uint8_t data2, ParamStore& ps);
    void onSlopeFader(uint8_t data2, ParamStore& ps);
    void fadersAreOf(int source) { m_faderSource = source >= 0 && source < kFaderSources ? source : 0; }
    void forgetFaderPlaces(int source) { if (source >= 0 && source < kFaderSources) m_faderPlaces[(size_t)source] = FaderPlaces{}; }
    void firstMovesAreOnlyPlaces(int source) {
        forgetFaderPlaces(source);
        if (source >= 0 && source < kFaderSources) m_faderPlaces[(size_t)source].firstMoveIsOnlyAPlace = true;
    }
    void pressesComeByRadio(bool byRadio) { m_pressesComeByRadio = byRadio; }

    void onStationPress(FxBank station, unsigned now_ms, ParamStore& ps);
    void onStationRelease(FxBank station, unsigned now_ms, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void onBigMovesPress() { interruptHolds(-1); holdPage(kBigMovesPage); }
    void onBigMovesRelease(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    bool stationSounds(FxBank station) const;
    static constexpr int kGrainSets = 4;
    void onFxKnobCC(int ccNumber, uint8_t data2, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void attachSynth(SurgeSynth* synth) {
        m_synth = synth;
    }
    struct KeyChoice { bool synthOn, soundsAtOnce, synthReady, bendsTheInput, isSampled; };
    static constexpr bool synthTakesKey(const KeyChoice& c) { return c.synthOn || (c.soundsAtOnce && c.synthReady && !c.bendsTheInput && !c.isSampled); }
    void followPattern(NoteSequencer* sequencer, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void letSynthMovesGo();
    void everythingToBase(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    const SynthMoves& synthMoves() const { return m_synthMoves; }
    const StripMoves& loopMoves() const { return m_loopMoves; }
    const PlayPads& play() const { return m_play; }
    PlayPads& play() { return m_play; }
    bool synthEngaged() const { return m_synthEngaged; }
    void keysSoundAtOnce(bool atOnce) { m_keysSoundAtOnce = atOnce; }
    void followTheMap(bool follows) { m_followsMap = follows; }
    bool followsTheMap() const { return m_followsMap; }
    void onMapDrum(int drum, int velocity, Sampler* sampler);
    void onMapDrumRelease(int drum, Sampler* sampler);
    void onEffectsPress() { interruptHolds(-1); holdPage(kEffectsPage); m_effectsDown = true; }
    void onEffectKey(int key, bool down, ParamStore& ps, class Lv2Host* homeFx, int holder = kOwnButtonHolds);
    void onStageSwitch(int which, ParamStore& ps);
    static constexpr int kFirstDrumKey = kApcFirstDrumKey;
    static constexpr int kNoMomentKeys = kNoKeys;
    void momentKeysOf(int source, int firstKey) { if (source >= 0 && source < kFaderSources) m_firstMomentKey[(size_t)source] = (int8_t)firstKey; }
    bool stationIsHeld() const { return m_pressedStation.has_value() && !m_stationHeldByRadio; }
    void onStopAllPress(unsigned now_ms, ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    void onStopAllRelease(ParamStore& ps, class Lv2Host* homeFx);
    void onEffectsRelease(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void undoPad(int note, ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    void dropRunningTake(unsigned now_ms, ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    void loadPlace(int place);
    void turnLoopLevel(int looper, float by, ParamStore& ps);
    void turnTempo(int steps, class LinkBridge* link);
    static bool holdDialThere(int page, int dial);
    bool synthThere(int parameter) const;
    float synthParameter(int parameter) const;
    int synthParameterTurnedLast() const { return m_synthTurnedLast; }
    std::array<char, kSynthTextRoom> synthParameterText(int parameter) const;
    const char* synthSoundName() const;
    const char* synthFamilyName() const;
    int synthSoundIndex() const { return m_synth ? m_synth->sound() : -1; }
    int synthKnobDial(int layer, int knob) const { return m_synth ? m_synth->knobDial(layer, knob) : -1; }
    const char* synthKnobName(int layer, int knob) const { return m_synth ? m_synth->knobName(layer, knob) : ""; }
    void turnSynthParameter(int parameter, float by, ParamStore& ps);
    void synthParameterToBase(int parameter);
    void turnSynthFader(SynthFader fader, uint8_t data2);
    void onDrumsLevel(uint8_t data2, ParamStore& ps);
    void stepSynthSound(int by);
    void stepSynthFamily(int by);
    void synthAsItCame();
    void setLive(bool live, ParamStore& ps);
    void stepKit(int by, Sampler* sampler);
    void turnPlayedDial(int dial, float by, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    float playedDialValue(int dial, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    float dialValueBesideTheInputs(int dial, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    void turnStationDial(int dial, float by, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    float stationDialValue(int dial, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    int stationPage() const;
    void holdPage(int page) { m_heldPage = page; m_holdWasUsed = false; m_momentaryIsNewest = false; }
    bool letGoOfPage(int page);
    int heldPage() const { return m_heldPage; }
    int heldLoop() const;
    bool adjustsHeldLoop(float by, ParamStore& ps);
    void beginBackToBase() { m_baseGestureHasUndo = false; }
    void playedDialToBase(int dial, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    void stationDialToBase(int dial, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    void bankToBase(int bankNote, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    void tempoToBase(class LinkBridge* link);
    void hushSynth();
    void nextMoveIsFinerBy(uint8_t lowBits) { m_lowBits = lowBits & 127; }
    void faderPlacesAre(int source, const uint8_t* places);
    void onUndo(ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    void onStopOrPlay(unsigned now_ms, ParamStore& ps, class LinkBridge* link, class AudioThread* audio, bool startsAnyPattern = true);
    void onNextStation(unsigned now_ms, ParamStore& ps);
    int secondPageOfTheStation() const;
    void onPunchPress(unsigned now_ms, ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    void onPunchRelease(unsigned now_ms, ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    bool isEmpty() const;
    void partnerKeepsTempo(bool keeps) { m_partnerKeepsTempo = keeps; }
    bool synthKnobs() const { return m_synthKnobs; }
    static constexpr int kPlayDialPage = kPatternPage;
    static constexpr int kDialBanks = kSoundBanks + 1;
    static constexpr int kBigMovesPage = kSoundBanks;
    static constexpr int kEffectsPage = kSoundBanks + 1;
    int dialPage() const;
    uint8_t dialsWithAMove() const;
    uint8_t keyboardDialsWithAMove() const;
    bool synthParameterHasAMove(int parameter) const;
    float dialValue(int dial, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void setDial(int dial, float v01, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void turnDialBy(int dial, int steps, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);

    void onShuffleButtonPress(int note, ParamStore& ps, class LinkBridge* link = nullptr);
    void onShuffleButtonRelease(int note, ParamStore& ps);
    void onInputPad(int input, bool down, ParamStore& ps);
    int heldInput() const;
    float inputLevel(int input, ParamStore& ps) const;
    bool inputRecordable(int input) const { return m_inputRecordable[input]; }
    void onQuantModePadPress(ParamStore& ps);
    bool landingGathers() const { return m_landing.collects(); }
    bool landingWaits() const { return m_landing.waits(); }
    bool landingIsChosen() const { return m_landing.anything(); }
    bool landsOnTheNextBar(int looper) const { return (m_landing.loops() >> looper & 1u) != 0; }
    bool looperPlaysAfterTheLanding(int looper) const {
        const bool now = m_landing.preset() >= 0 ? (m_presets.mask(m_landing.preset()) >> looper & 1u) != 0 : m_looperPlaying[looper];
        return now != landsOnTheNextBar(looper);
    }
    int presetOfTheLanding() const { return m_landing.preset(); }
    bool buildRuns() const { return m_ride.runs(); }
    double buildBarsLeft() const { return m_ride.runs() ? m_rideBarsLeft : 0.0; }
    bool buildLengthsAreOffered() const { return stationIsHeld() && m_pressedStation == FxBank::Build && m_masterLenSamples != 0; }
    bool quantAllBeats() const { return m_quantAllBeats; }
    void onAutomationPress(unsigned now_ms);
    void onAutomationRelease(unsigned now_ms);
    void onAutomationHeld(bool down, unsigned now_ms);
    void onLoopMeant(int looper, bool down);
    void onWholeLoopHeld(bool down) { m_wholeLoopHeld = down; }
    int shuffleMode() const { return m_shuffleMode; }
    FxBank activeBank() const { return m_activeBank; }
    bool bankFlashActive() const { return m_bankFlashReleaseAt != 0; }
    FxBank bankFlashWhich() const { return m_bankFlashWhich; }

    void onSidechainLooperToggle(int looper, ParamStore& ps);
    bool looperIsSidechainSource(int looper) const { return m_looperIsSidechainSource[looper]; }

    PerformanceControls performanceControls(ParamStore& ps, const Sampler* sampler) const;
    void onRecPress(ParamStore& ps, AudioThread* audio);
    uint32_t savedPerformances() const { return m_savedPerformances; }
    int loadingPerformance() const { return m_loadingPerformance; }
    unsigned failedLoads() const { return m_failedLoads; }

    bool looperHasContent(int looper) const { return m_looperHasContent[looper]; }
    bool looperPlaying(int looper) const { return m_looperPlaying[looper]; }
    bool looperRecording(int looper) const { return m_looperRecording[looper]; }
    double looperFinishesAtSamples(int looper) const { return m_looperFinishTargetPending[looper]; }
    uint8_t looperHolds(int looper) const { return m_looperHolds[looper]; }
    void takesHear(uint8_t what) { for (int lp = 0; lp < kLooperCount; lp++) if (m_looperRecording[lp]) m_looperHolds[lp] |= what; }
    bool looperFinishing(int looper) const { return m_looperFinishTargetPending[looper] != 0.0f; }
    bool recordsDrumFrom(int note) const { return m_keyRoute[note & 127] == KeyRoute::DrumRecord; }
    PresetLight presetLight(int preset) const { return m_presets.light(preset); }
    uint8_t microrepeatDiv() const { return m_microRepeatDiv; }
    bool parametersPadTakesTurns() const { return (m_play.dialsOnPage() ? 1 : 0) + (m_harmony.chordIsOn() ? 1 : 0) + (m_harmony.scaleIsOn() ? 1 : 0) > 1; }
    PlayLight parametersPadLight(unsigned turn) const {
        if (!m_harmony.isOn()) return m_play.parametersLight();
        PlayLight shown[3];
        unsigned count = 0;
        if (m_play.dialsOnPage()) shown[count++] = PlayLight::Yellow;
        if (m_harmony.chordIsOn()) shown[count++] = PlayLight::Green;
        if (m_harmony.scaleIsOn()) shown[count++] = PlayLight::Red;
        return shown[turn % count];
    }
    const KeyHarmony& harmony() const { return m_harmony; }
    float heldDialValue(SoundBank bank, int knobIdx, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);

private:
    void expectFinish(int looper, long targetSamples, long writtenSamples, unsigned now_ms);
    void abandonTake(int looper, unsigned now_ms, ParamStore& ps, AudioThread* audio, float keptLength = 0.0f);
    void throwTake(int looper, unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio);
    struct LadderLength {
        double anchor = 1.0;
        double past = 0.0;
        double future = 0.0;
        double overshoot = 0.0;
        double beats = 0.0;
    };
    static LadderLength lengthOfALaterTake(double takeBeats, double phraseBeats, bool everyBeat);
    struct TakeLength {
        double samples = 0.0;
        double bpm = 0.0;
        double beats = 0.0;
        bool setsTempo = false;
        double sessionBpm = 120.0;
        LadderLength ladder;
        double tempoScale = 1.0;
        double oneBeatSamples = 1.0;
        double takeBeats = 0.0;
    };
    long samplesOfTheTake(int looper, unsigned now_ms, AudioThread* audio) const;
    TakeLength lengthAsFirstTake(int looper, long samples, LinkBridge* link) const;
    TakeLength lengthAsLaterTake(long samples, double masterLen, ParamStore& ps, LinkBridge* link) const;
    void rememberBiasOfTheTake(int looper, ParamStore& ps, AudioThread* audio);
    void closeTakeAtTheLongestLoop(int looper, unsigned now_ms, const GridTelemetry& telemetry, ParamStore& ps, class LinkBridge* link, AudioThread* audio);
    SoundBank activeSoundBank() const;
    void applyBankDial(SoundBank bank, int knobIdx, float v, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    PlayPads m_play;
    TapTempo m_tapTempo;
    double m_tappedBpm = 0.0;
    uint8_t m_wholeTempoLowBits = 0;
    bool noLoopHoldsTheTempo() const;
    void beatTheTempo(double bpm, LinkBridge* link);
    DeliberateDoubleTap m_drumTap;
    void applySynthKnob(int knobIdx, uint8_t data2, int lastRaw, ParamStore& ps);
    SurgeSynth* m_synth = nullptr;
    bool m_synthEngaged = false;
    bool m_keysSoundAtOnce = false;
    bool m_synthSounds = false;
    bool m_partnerKeepsTempo = false;
    bool m_followsMap = false;
    bool m_looperHeldFromTheMap[kLooperCount] = {};
    std::bitset<Sampler::NUM_DRUM> m_mapDrumsPlaying, m_mapDrumsRecording;
    int m_kitButton = -1;
    int m_factoryKit = -1;
    int m_finishedTake = -1;
    int m_synthTurnedLast = -1;
    bool m_cloudFollows = false;
    double m_turnedBpm = 0.0;
    void takeSamplerState(int preset, Sampler* sampler);
    void finishRunningTakes(unsigned now_ms, ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    int nextEmptyLoop() const;
    void undoTake(ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    void keepSynthForUndo();
    synthpatch::State m_synthBefore;
    int m_punchedLooper = -1;
    bool keyGoesToSynth(int note, class Sampler* sampler) const;
    bool synthTakesWheels() const { return m_synth && (m_synthEngaged || (m_synthSounds && !m_liveEngaged)); }
    bool m_synthKnobs = false;
    bool m_shiftUsedForSynthLayer = false;
    struct TurnedDial { int page = -1; float shown = 0.0f; float reached = 0.0f; };
    TurnedDial m_turnedDials[kFxKnobCount];
    bool m_looperHeld[kLooperCount] = {};
    unsigned m_looperHoldStart[kLooperCount] = {};
    unsigned m_looperHoldEraseMs[kLooperCount] = {};
    bool m_pressesComeByRadio = false;
    bool m_looperHoldErasable[kLooperCount] = {};
    bool m_looperPlayingBeforePress[kLooperCount] = {};
    bool m_looperPlaying[kLooperCount] = {};
    bool m_looperHasContent[kLooperCount] = {};
    bool m_looperWrapLenStaleAfterWipe[kLooperCount] = {};
    bool m_looperRecording[kLooperCount] = {};
    float m_looperFinishTargetPending[kLooperCount] = {};
    uint8_t m_looperHolds[kLooperCount] = {};
    unsigned m_looperFinishPendingSinceMs[kLooperCount] = {};
    unsigned m_looperFinishOverdueMs[kLooperCount] = {};
    unsigned m_looperFinishOverduePolls[kLooperCount] = {};
    unsigned m_recordStartMs[kLooperCount] = {};
    bool m_looperShiftHeldDuringTake[kLooperCount] = {};
    double m_looperFoldSumStart[kLooperCount] = {};
    uint64_t m_looperFoldSamplesStart[kLooperCount] = {};
    float m_looperFoldFraction[kLooperCount] = {};
    double m_looperChainSumStart[kLooperCount] = {};
    uint64_t m_looperChainSamplesStart[kLooperCount] = {};
    double m_looperChainLatency[kLooperCount] = {};
    long m_latencyBiasWritten = 0;
    bool m_looperPauseOthersOnFinish[kLooperCount] = {};
    bool m_localTransportRunning = false;

    PresetButtons m_presets;
    PerformanceButtons m_performanceButtons;
    uint32_t m_savedPerformances = 0;
    int m_loadingPerformance = -1;
    unsigned m_failedLoads = 0;
    bool m_saveWaitsForPattern = false;
    bool m_looperKeepsBias[kLooperCount] = {};
    uint32_t m_returnedLoopsSeen = 0;
    void followReturnedLoops(ParamStore& ps, LinkBridge* link);
    void noHeldLoopIsErased();
    uint32_t moveChanges() const;
    bool movesWaitToBeKept() const;
    void keepMovesForACrash(unsigned now_ms);
    void bringSynthMoves(const StoredMoves& moves);
    void followPerformances(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio);
    void startLoadedPerformance(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio);
    void dropLoops(unsigned now_ms, ParamStore& ps, AudioThread* audio, bool finishRecordings);
    void savePerformance(ParamStore& ps, AudioThread* audio, const NotePattern* livePattern);

    uint8_t m_microRepeatDiv = 0;
    bool m_shift = false;
    bool m_liveEngaged = false;
    bool m_sustainHeld = false;
    bool m_sustainLatched = loadSustainLatch();
    bool m_inputsForced = false;
    bool m_drumRecordMode = false;
    static constexpr int kHeldDrumKeyCap = 25;
    int m_heldDrumKeys[kHeldDrumKeyCap] = {};
    int m_heldDrumKeyCount = 0;

    enum class KeysMode : uint8_t { Normal = 0, MultiKey = 1 };
    KeysMode m_keysMode = KeysMode::Normal;

    int m_transposeVoiceNote[kTransposeVoices] = {-1, -1, -1, -1, -1, -1};
    uint32_t m_transposeVoiceOrder[kTransposeVoices] = {};
    uint32_t m_transposeVoiceCounter = 0;
    int allocateTransposeVoice(int note);
    void releaseTransposeVoice(int note, ParamStore& ps);
    long m_masterLenSamples = 0;
    int m_monitorFoldSlot = -1;
    int monitorFoldSlot(ParamStore& ps);
    void armResampleFoldWindow(int looper, class AudioThread* audio);
    float takeResampleFoldFraction(int looper, class AudioThread* audio) const;
    double takeResampleChainLatency(int looper, class AudioThread* audio) const;
    long takeLatencyBias(int looper, class AudioThread* audio) const;
    long takeLatencyBias(int looper, long dryBias, class AudioThread* audio) const;

    using StationDials = std::array<std::array<float, kFxKnobCount>, kSoundBanks>;
    static StationDials restingDials();
    StationDials m_dial = restingDials();
    static constexpr float kSameDialPlace = 1.0e-4f;
    struct DroppedStation {
        struct Move { SoundBank bank; int dial; float value; };
        std::array<Move, 2 * kFxKnobCount> moves{};
        int count = 0;
        bool dropped = false;
    };
    DroppedStation m_droppedBuild, m_droppedCloud;
    std::bitset<256> m_silentLanes;
    std::optional<FxBank> m_pressedStation;
    template <typename Visit>
    static void eachDialOfStation(FxBank station, bool withFilter, Visit visit);
    void selectStation(FxBank station, unsigned now_ms, ParamStore& ps);
    void dropStation(FxBank station, bool withFilter, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void bringStationBack(FxBank station, bool withFilter, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    struct DialPlace { SoundBank bank; int dial; };
    void cleanDials(const DialPlace* places, int count, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void cleanBigMoves(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void cleanEffects(ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void setPageDial(int page, int dial, float v01, ParamStore& ps, Sampler* sampler, Lv2Host* homeFx);
    void applyFormantDial(float v01, ParamStore& ps);
    float formantDial(ParamStore& ps);
    float loopVolume(int looper, const ParamStore& ps) const;
    float m_formantDial = kFormantDialCentre;
    int m_touchedLooper = -1;
    int m_thrownTakeLooper = -1;
    static constexpr int kFaderSources = 32;
    struct FaderPlaces { int touchedLoop = -1, allLoops = -1, slope = -1, drums = -1;
        std::array<int, kSynthFaders> synth{ -1, -1 };
        std::array<int, kFxKnobCount> knobs{ -1, -1, -1, -1, -1, -1, -1, -1 };
        bool firstMoveIsOnlyAPlace = false;
    };
    std::array<FaderPlaces, kFaderSources> m_faderPlaces{};
    int m_faderSource = 0;
    SynthMoves m_synthMoves;
    MovesJournal m_movesJournal{ kLooperCount };
    bool pressesTheShelf(int note, ParamStore& ps);
    static ShelfPlace shelfPlaceOf(Hold hold, int family, int note);
    std::bitset<kApcRows * kApcCols> m_shelfPads;
    int m_shelfFamily = 0;
    int m_kitFamily = 0;
    std::array<int, kSoundShelves> m_lastFamilyOn{};
    void openFamily(int family);
    void openShelf(int shelf) { openFamily(shelf * kShelfFamilies + m_lastFamilyOn[(size_t)shelf]); }
    std::optional<uint32_t> m_movesKept;
    unsigned m_movesKeptAt = 0;
    uint32_t m_synthSoundChanges = 0;
    StoredMoves m_synthMovesToReturn;
    StripMoves m_loopMoves{ kLoopValueRests };
    uint32_t m_loopsMeant = 0;
    uint32_t m_loopsAdjusted = 0;
    bool m_quantiseIsHeld = false;
    struct DialHand { int64_t atMicros = INT64_MIN / 2; const HoldRow* hold = nullptr; };
    std::array<DialHand, kFxKnobCount> m_dialHands{};
    bool wholeLoop() const { return m_shift || m_wholeLoopHeld; }
    bool keepsItsOldJob(int dial);
    void turnLoopValue(int looper, LoopValue v, float now, ParamStore& ps);
    void applyLoopValue(int looper, LoopValue v, float now, ParamStore& ps);
    void tellLoopValues(int looper, ParamStore& ps);
    void noteLoopMoveUndoable();
    void followMoves(const GridTelemetry& telemetry, ParamStore& ps);
    void quantiseHoldEnds(ParamStore& ps);
    void loopStartsClean(int looper, ParamStore& ps);
    static int synthMoveOf(int lane);
    std::optional<unsigned> m_dubHeldSince;
    void synthDialTurned(int lane, float before, float now, ParamStore& ps);
    bool moveRuns(int lane) const;
    uint8_t dialsWithAMoveOn(int page) const;
    void beginBaseUndo();
    void takeBackSynthMove(int parameter);
    void adoptLoopVolumes(ParamStore& ps);
    void takeLoopBalance(const LoopBalance& balance);
    bool mayBeHeard(int looper) const { return m_looperHasContent[looper] || (m_outgoingLoops >> looper & 1u); }
    LoopBalance m_balance;
    std::optional<LoopBalance> m_arrivingBalance;
    uint32_t m_outgoingLoops = 0;
    FxBank m_activeBank = FxBank::Dub;
    unsigned m_bankFlashReleaseAt = 0;
    FxBank m_bankFlashWhich = FxBank::Dub;
    static constexpr unsigned kBankFlashMs = 150;
    bool m_dubShiftMode = false;
    bool m_samplerPage = false;

    bool m_granulatorLatched = false;
    GranularDials m_granular;
    SamplerSound m_stateSound[kPresetCount];
    SamplerSound samplerSound(const Sampler& sampler) const;
    void applySamplerSound(const SamplerSound& sound, Sampler& sampler);
    void onPresetPress(int preset, unsigned now_ms, ParamStore& ps, Sampler* sampler);
    void applyGranulatorMorph(Sampler* sampler);
    float m_grainWeight[kGrainSets] = {};
    float grainKeysDial() const;
    void turnGrainKeys(float v01, Sampler* sampler);
    void shapeKeyGrains(int dial, float v01, Sampler* sampler);

    bool m_looperIsSidechainSource[kLooperCount] = {};

    int m_shuffleMode = 0;
    Automation m_automation;
    bool m_wholeLoopHeld = false;
    Landing m_landing;
    std::bitset<kApcRows * kApcCols> m_landingPads;
    RideClock m_ride;
    int m_rideAsked = 0;
    bool m_rideEnds = false;
    int m_rideOrder = 0;
    double m_rideBarsLeft = 0.0;
    int m_barsSaid = 0;
    double m_lastBeat = 0.0;
    double m_lastBpm = 0.0;
    unsigned m_lastBeatMs = 0;
    void startBuild(int length);
    void endBuild();
    bool takesForTheLanding(int note);
    void quantisePadLetGo(ParamStore& ps, class LinkBridge* link);
    void landNow(ParamStore& ps);
    void followRideAndLanding(unsigned now_ms, ParamStore& ps, class LinkBridge* link, class Lv2Host* homeFx);
    struct SessionBeat { bool valid = false; double beat = 0.0; double bpm = 0.0; };
    SessionBeat sessionBeat(const class LinkBridge* link) const;
    void hearTheLoops(const GridTelemetry& telemetry, ParamStore& ps);
    LoopBeat m_loopBeat;
    int64_t m_beatAskedAtMicros = 0;
    int m_pitchKnobAt = 64 << 7;
    int m_pitchHeardAt = 64 << 7;
    int pitchWithoutAJump(int place);
    int m_newestLoop = -1;
    static_assert(kVolumeEffectLoops == kLooperCount);
    int newestPlayingLoop() const;
    uint32_t loopsWithSound() const;
    double beatsOf(double samples, double masterLen, double masterBeats) const;
    void followAutomation(const GridTelemetry& telemetry, ParamStore& ps);
    std::optional<Automation::Kept> m_effectsBeforeBase;
    std::optional<SynthMoves::AllLanes> m_synthMovesBeforeBase;
    bool m_inputRecordable[kApcInputRouteCount] = { inputRecordableAtBoot(0), inputRecordableAtBoot(1) };
    bool m_quantAllBeats = loadQuantAllBeats();

    void applyRecPlayCycle(int looper, unsigned now_ms, ParamStore& ps, class LinkBridge* link, class AudioThread* audio = nullptr);
    uint32_t playingLooperMask() const;
    void applyPreset(int p, ParamStore& ps);
    void applyPresetOnPress(int p, ParamStore& ps);
    void applyMask(uint32_t mask, ParamStore& ps);
    void interruptHolds(int note, bool keepsPerformanceArm = false);
    void eraseLooper(int looper, ParamStore& ps);
    void expireLoopUndoOnArm(int looper);

    enum class UndoKind : uint8_t { ClearAll, LoopErase, PatternClear, PresetSlot, PerformanceDelete, DrumClear, DialsToBase, TakeFinished, SynthSound, SynthMove, EffectMove, LoopMove };
    static constexpr int kUndoKinds = 12;
    struct DialBefore { bool known = false; float value = 0.0f; };
    DialBefore m_dialsBefore[kDialBanks][kFxKnobCount];
    struct KeysAndInputs { bool known = false; KeyHarmony harmony; std::array<float, kApcInputRouteCount> levels{}; };
    KeysAndInputs m_playersBefore;
    void keysAndInputsToBase(ParamStore& ps);
    void restoreKeysAndInputs(ParamStore& ps);
    struct InputPad { bool held = false; bool switchesOnRelease = false; bool turned = false; };
    InputPad m_inputPads[kApcInputRouteCount];
    void switchInputRoute(int input, ParamStore& ps);
    bool soundGoesIntoATake() const;
    bool adjustsHeldInputs(const std::function<float(float)>& turned, ParamStore& ps);
    bool echoesMayRunAway() const { return m_effectsDown || m_throwsDelay; }
    static float highestCalmFeedback(ParamStore& ps);
    void calmRunawayEchoes(ParamStore& ps);
    bool m_effectsDown = false;
    bool m_throwsDelay = false;
    bool m_gateKeyDown = false;
    struct HeldDial { bool laid = false; SoundBank bank = SoundBank::Build; int dial = 0; float dialUnderneath = 0.0f; };
    std::array<HeldDial, 2> m_heldDials;
    HeldDial* heldOver(SoundBank bank, int dial);
    void holdDialAt(HeldDial& over, SoundBank asked, int askedDial, float v, ParamStore& ps, class Lv2Host* homeFx);
    void letGoOfDial(HeldDial& over, ParamStore& ps, class Lv2Host* homeFx);
    bool m_baseGestureHasUndo = false;
    uint32_t m_stoppedTogether = 0;
    int m_heldPage = -1;
    bool m_holdWasUsed = false;
    struct LivePress { bool down = false, switched = false, onlyLooks = false, liveBefore = false; unsigned sinceMs = 0; KeysMode modeBefore = KeysMode::Normal; };
    LivePress m_livePress;
    struct MetronomePress { bool down = false, turned = false; int shuffleBefore = 0; class LinkBridge* link = nullptr; };
    MetronomePress m_metronomePress;
    static constexpr double kSlowestOnADial = 60.0, kFastestOnADial = 180.0;
    MomentaryDials m_momentary;
    bool m_momentaryIsNewest = false;
    void holdMomentary(Hold held) { m_momentary.press(held); m_momentaryIsNewest = true; }
    void liveOnlyLooks(ParamStore& ps);
    template <typename Turned> bool turnsAMomentaryDial(int dial, const Turned& turned, ParamStore& ps);
    float pageDialValue(int page, int dial, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    void turnPageDial(int page, int dial, float by, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    void keepLoopAsBeforeTheHold(int looper, ParamStore& ps);
    uint8_t m_lowBits = 0;
    int finePlace(uint8_t data2) const { return data2 >= 127 ? kFaderTop : ((int)data2 << 7) + m_lowBits; }
    static float baseOfDial(SoundBank bank, int dial, const SurgeSynth* synth);
    float baseOfDial(SoundBank bank, int dial) const { return baseOfDial(bank, dial, m_synth); }
    void dialToBase(SoundBank bank, int dial, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    void setBankDial(SoundBank bank, int dial, float v, ParamStore& ps, class Sampler* sampler, class Lv2Host* homeFx);
    uint32_t m_undoSerial[kUndoKinds] = {};
    uint32_t m_undoCounter = 0;
    int newestUndoKind(bool withTakes, bool withThrownTakes = true) const;
    void noteUndoable(UndoKind kind) { m_undoSerial[(int)kind] = ++m_undoCounter; }
    void forgetUndo(UndoKind kind) { m_undoSerial[(int)kind] = 0; }
    bool undoValid(UndoKind kind) const;
    void undoNewest(bool withThrownTakes, ParamStore& ps, LinkBridge* link, AudioThread* audio);
    void undoNewestOrRunningTake(unsigned now_ms, ParamStore& ps, LinkBridge* link, AudioThread* audio);
    bool takeRuns() const;
    bool m_erasedLoopWasATake = false;
    uint32_t m_padsToBringBack = 0;
    bool m_undoAvailable = false;
    void refreshUndoAvailable();
    void forgetUndoForLoad();

    struct ClearedSet {
        std::vector<std::pair<int, float>> params;
        uint32_t content = 0;
        uint32_t playing = 0;
        uint32_t sidechain = 0;
        long masterLen = 0;
        float bpm = 0.0f;
        int shuffleMode = 0;
        Automation::Kept effects;
        StripMoves::AllLanes loopMoves;
        SynthMoves::AllLanes synthMoves;
        bool patternRan = false;
        PresetButtons presets;
        LoopBalance balance;
    };
    ClearedSet m_clearedSet;
    void keepClearedSet(ParamStore& ps);
    void restoreClearedSet(ParamStore& ps, LinkBridge* link);

    struct ErasedLoop {
        int looper = -1;
        bool playing = false;
        bool sidechain = false;
        bool emptiedTheSet = false;
        uint32_t presetSlots = 0;
        float masterLen = 0.0f;
        float bpm = 0.0f;
        float beats = 0.0f;
        float masterLooper = 0.0f;
        Automation::LoopKept effects;
        StripMoves::HostLanes values;
        std::vector<SynthMoves::Loose> synthMoves;
    };
    void takeOwnMoves(ErasedLoop& kept, int looper);
    ErasedLoop m_erasedLoop;
    ErasedLoop m_thrownTake;
    static bool isStillKept(const ErasedLoop& e);
    bool canComeBack(const ErasedLoop& e) const { return isStillKept(e) && !m_looperHasContent[e.looper] && !m_looperRecording[e.looper]; }
    void restoreLoop(const ErasedLoop& e, ParamStore& ps, LinkBridge* link);
    void adoptPeerGrid(ParamStore& ps, LinkBridge* link);
    bool anyTakeRuns() const;

    struct ClearedPreset {
        int slot = -1;
        bool overwritten = false;
        bool owesStateClear = false;
        bool owesPresetClear = false;
        PresetButtons::Slot before;
        SamplerSound sound;
    };
    ClearedPreset m_clearedPreset;
    std::vector<NotePattern> m_clearedPresetPattern = std::vector<NotePattern>(1);
    void keepPresetSlot(int slot, const PresetButtons::Slot& before, bool overwritten, Sampler* sampler);
    void expirePresetUndo(Sampler* sampler, bool sendDeferredClears);
    bool presetSlotRestorable() const;
    void restorePresetSlot(Sampler* sampler);

    int m_drumUndoSlot = -1;
    int freeStateSlotForUndo() const;
    void clearDrumsKeepingUndo(Sampler* sampler);
    void expireDrumUndo(Sampler* sampler);

    enum class KeyRoute : uint8_t { None, Pattern, Synth, Sampler, DrumRecord, Transpose };
    KeyHarmony m_harmony;
    SecondTap m_harmonyTap;
    struct HarmonyHold { bool held = false; bool isSecondTap = false; };
    HarmonyHold m_harmonyHold;
    bool m_scaleBeforeTheTap = false;
    bool m_pageBeforeTheTap = false;
    void pressParametersPad(unsigned now_ms, ParamStore& ps);
    void emptyThePattern();
    void chooseScale(float dial01, ParamStore& ps);
    void publishHarmony(ParamStore& ps);
    bool dialChoosesScale(int dial) const { return dial == 0 && m_harmonyHold.held && m_harmonyHold.isSecondTap && m_heldPage < 0; }
    SoundingNotes notesOfKey(int key, const Sampler* sampler) const;
    KeyRoute soundKey(int key, int vel, Sampler* sampler);
    void silenceKey(int key, Sampler* sampler);
    void endNote(int note, Sampler* sampler);
    std::array<SoundingNotes, 128> m_notesOfKey;
    std::array<uint8_t, 128> m_keysOnNote{};
    std::bitset<128> m_noteOnSynth;
    std::bitset<kHolders> m_effectHolders[kEffectKeys];
    std::bitset<kHolders> m_repeatHolders[5];
    static constexpr int kMomentKeys = 12;
    struct PageVisit { int note = -1; bool turned = false; bool playPage = false; bool synthKnobs = false; };
    void visitBegins(int note, bool playPage, bool synthKnobs) { m_visit = { note, false, playPage, synthKnobs }; }
    void visitEnds(int note);
    PageVisit m_visit;
    struct ModeVisit { bool held = false; bool played = false; PlayMode before = PlayMode::Free; };
    ModeVisit m_modeVisit;
    void modeVisitEnds();
    bool m_eraseIsNear[kLooperCount] = {};
    double m_nextLengthBeats = 0.0;
    void followNextLength(unsigned now_ms, const GridTelemetry& telemetry, ParamStore& ps, class LinkBridge* link, class AudioThread* audio);
    bool isEmptyBeside(int looper) const;
    struct PadHold { int source = 0; unsigned sinceMs = 0; bool drumsComeFirst = false; };
    PadHold padHoldFrom(unsigned now_ms) const;
    bool lendsKeysTo(const PadHold& hold, unsigned now_ms) const;
    void holdStation(FxBank station, int page, unsigned now_ms);
    std::array<int8_t, kFaderSources> m_firstMomentKey = [] { std::array<int8_t, kFaderSources> keys{}; keys.fill(kFirstDrumKey); return keys; }();
    PadHold m_stationHold;
    PadHold m_parametersHold;
    bool m_stationHeldByRadio = false;
    std::optional<unsigned> m_drummedAtMs;
    bool m_cutByStopAll = false;
    bool m_stoppedPattern = false;
    unsigned m_stoppedAtMs = 0;
    KeyRoute m_keyRoute[128] = {};
    void forgetLooperFromPresets(int looper);
    void noteDrumKeyDown(int keyIdx);
    void noteDrumKeyUp(int keyIdx);
    int heldLoadedDrumKey(const Sampler* sampler) const;
    void requestPresetDrumStore(int preset, Sampler* sampler);
    void settlePresetDrumStores(Sampler* sampler);
    void updateLocalTransport(class LinkBridge* link);
};

inline int soundShelfOf(int note) {
    const int looper = gridLooperIndex(note / kApcCols, note % kApcCols);
    return looper >= 0 && looper < kSoundShelves ? looper : kNothingChosen;
}

inline int shelfFamilyOf(int note) {
    for (int g = 0; g < kShelfFamilies; g++) if (note == kApcBeatPadNotes[kShelfFamilies - 1 - g]) return g;
    return kNothingChosen;
}

inline std::optional<Hold> ApcGrid::shelfInHand() const {
    const HoldRow* const row = m_followsMap ? nullptr : m_momentary.newest();
    if (!row) return {};
    const bool offered = row->held == Hold::Live ? m_synth && soundShelf().hasSounds() : row->held == Hold::Drum && soundShelf().hasKits();
    return offered ? std::optional<Hold>(row->held) : std::nullopt;
}

inline ShelfPlace ApcGrid::shelfPlaceOf(Hold hold, int family, int note) {
    const int looper = gridLooperIndex(note / kApcCols, note % kApcCols);
    const int kind = kApcRows - 1 - note / kApcCols;
    if (looper < 0 || kind >= (hold == Hold::Live ? kShelfKinds : 1)) return {};
    return { family, kind * kShelfPlacesInAKind + looper % kShelfPlacesInAKind };
}

inline int ApcGrid::shapeOnThePad(int note) const { return shelfInHand() == Hold::Live && soundShelfOf(note) < 0 ? soundShape() : 0; }

inline ShelfPlace ApcGrid::chosenSound() const { return m_synth ? soundShelf().placeOfSynthSound(m_synth->patchState().sound) : ShelfPlace{}; }

inline ApcGrid::ShelfLight ApcGrid::shelfLight(int note) const {
    const std::optional<Hold> hold = shelfInHand();
    if (!hold) return ShelfLight::NotOfTheShelf;
    if (const int family = shelfFamilyOf(note); family >= 0) return family == familyInHand(*hold) % kShelfFamilies ? ShelfLight::Chosen : ShelfLight::There;
    if (const int shelf = soundShelfOf(note); shelf >= 0 && *hold == Hold::Live) return shelf == m_shelfFamily / kShelfFamilies ? ShelfLight::Chosen : ShelfLight::There;
    if (gridLooperIndex(note / kApcCols, note % kApcCols) < 0) return ShelfLight::NotOfTheShelf;
    const ShelfPlace p = shelfPlaceOf(*hold, familyInHand(*hold), note);
    const bool isSound = *hold == Hold::Live;
    if (!(isSound ? soundShelf().synthSound(p) >= 0 : soundShelf().hasKit(p))) return ShelfLight::Dark;
    const ShelfPlace chosen = isSound ? chosenSound() : chosenKit();
    return chosen.family == p.family && chosen.place == p.place ? ShelfLight::Chosen : ShelfLight::There;
}

}
#endif
