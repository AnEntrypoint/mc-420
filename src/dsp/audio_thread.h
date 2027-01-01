#ifndef ALOOP_AUDIO_THREAD_H
#define ALOOP_AUDIO_THREAD_H

#include <cstdint>
#include <string>

#include "../storage/save_status.h"
#include "block_flight.h"
#include "gap_witness.h"
#include "playback_pacing.h"

namespace aloop {

struct ParamStore;
class  LinkBridge;
class  Sampler;
class  SurgeSynth;
class  NoteSequencer;
class  Lv2Host;
class  PerformanceStore;

struct AudioConfig {
    int sampleRate = 48000;
    int blockSize  = 32;
    int channels   = 1;
    int homeFxCore = -1;
    int userFxCore = -1;
    int rtPriority = 95;
    std::string userDir = "/effects/user";
    bool disableCore3Lv2 = false;
    bool diagExtFreqTrace = false;
    bool stereoOut = false;

    bool linkEnabled = true;
    bool shareGrid = false;
    std::string linkIface = "wlan0";
    int linkIfaceWaitSec = 60;

    std::string midiDevice = "auto";
    std::string instrumentDevice = "";
    std::string instrumentDeviceMatch = "";
    std::string ko2DeviceMatch = "";
    int ko2PeriodFrames = 64;
    bool midiClockOut = true;
    std::string audioDevice = "hw:UAC2Gadget,0";
    int latencyTrimSamples = 0;

    bool usbRecordEnabled = true;
    std::string usbMountPoint = "/media/aloop-usb";
    int usbChunkMinutes = 10;
    int usbChunkCount = 6;
    int poolMb = 0;
    bool memoryLocked = false;
    int synthVoices = 0;
    float synthSpace = -1.0f;
    int synthCore = -2;
    int synthArenaMb = 8;
    bool duplexRestart = false;
    int debugTapSeconds = 0;
    bool playbackRefill = true;
    int instrumentPeriods = 0;
    std::string hardwareWatchdog;
    int playbackGateFrames = kPlaybackGateFrames;
    int roundTripFrames = 0;
    int playbackGateCeilingFrames = kPlaybackGateCeilingFrames;
};

class AudioThread {
public:
    bool start(const AudioConfig& cfg, struct ParamStore* controlStore = nullptr,
               class LinkBridge* link = nullptr);
    void stop();
    void followInstrumentRoute();
    bool instrumentLost() const;

    struct Telemetry {
        float    coreBusyPct[4] = {0,0,0,0};
        uint64_t xruns = 0;
        uint64_t xrunsCapture = 0;
        uint64_t xrunsPlayback = 0;
        uint64_t xrunsPlaybackFollow = 0;
        uint64_t skippedFrames = 0;
        uint64_t stallReadi = 0;
        uint64_t stallWritei = 0;
        uint64_t presetStores = 0;
        uint64_t presetStoreFailures = 0;
        uint64_t presetStoreLastUs = 0;
        uint64_t presetStoreMaxBlockUs = 0;
        uint32_t samplerStatesFilled = 0;
        uint32_t samplerStateSwitches = 0;
        uint32_t samplerStateMaxUs = 0;
        bool     linkSynced = false;
        int      linkPeers  = 0;
        bool     linkPlaying = false;
        double   bpm = 0.0;
        bool     monitorMode = false;
        bool     glitchEngaged = false;
        bool     usbRecording = false;
        uint64_t usbRecOverruns = 0;
        float    inPeak = 0.0f;
        float    inputPeak[2] = {0.0f, 0.0f};
        float    inputLevel[2] = {0.5f, 0.5f};
        float    outPeak = 0.0f;
        float    masterPeak = 0.0f;
        float    stageFin = 0.0f;
        float    stageFinFx = 0.0f;
        float    stageDryGate = 0.0f;
        float    stagePre = 0.0f;
        float    stagePost = 0.0f;
        float    keysMultimode = 0.0f;
        float    effSpeed = 1.0f;
        float    sustainCmd = 0.0f;
        float    sustainGate = 0.0f;
        float    inputRecordable[2] = {1.0f, 1.0f};
        float    fxBank = 0.0f;
        float    quantAllBeats = 0.0f;
        float    keyHarmony = 0.0f;
        float    barsToTheDrop = 0.0f;
        float    alsaRoundTripSamples = 0.0f;
        float    servoRoundTripSamples = 0.0f;
        float    roundTripTargetSamples = 0.0f;
        uint64_t silentGaps = 0;
        float    silentGapFrames = 0.0f;
        uint64_t roundTripDroppedFrames = 0;
        aloop::GapReport lastGap;
        aloop::LateBlocks lateBlocks;
        aloop::LongestBlocks longestBlocks;
        float    playbackGateSamples = 0.0f;
        float    latencyTrimSamples = 0.0f;
        float    latencyBiasSamples = 0.0f;
        double   resampleFoldSum = 0.0;
        uint64_t resampleFoldSamples = 0;
        double   resampleChainSum = 0.0;
        uint64_t resampleChainSamples = 0;
        float    linkPhaseErrBeats = 0.0f;
        float    masterPhaseBeats = 0.0f;
        int      shuffleMode = 0;
        float    grooveBeatLenSamples = 0.0f;
        float    grooveSwingOffsetSamples = 0.0f;
        float    grooveSwingGridBeats = 0.0f;
        static constexpr int kLoopers = 20;
        bool     looperRec[kLoopers]  = {};
        bool     looperPlay[kLoopers] = {};
        float    looperVol[kLoopers]  = {};
        float    looperLevel[kLoopers] = {};
        float    looperWriteIdx[kLoopers] = {};
        float    looperWrapLen[kLoopers] = {};
        float    looperReadPos[kLoopers] = {};
        float    looperStateFlags[kLoopers] = {};
        float    looperLatencyBias[kLoopers] = {};
        bool     looperHasContent[kLoopers] = {};
        uint32_t poolChunks = 0;
        uint32_t poolFreeChunks = 0;
        uint64_t poolExhausted = 0;
        bool     poolLocked = false;
        int      loopActiveLoopers = 0;
        uint64_t audioSampleCount = 0;
        uint64_t lastTakeArmSample = 0;
        double   writeIdxMicros = 0.0;
        int32_t  armLeadSamples = 0;
        uint64_t armLeadsClamped = 0;
        uint64_t armsHeldBack = 0;
        uint64_t loopJournals = 0;
        uint32_t loopsReturned = 0;
        int64_t  framesAway = 0;
        double   lastTakeSpanSamples = 0.0;
        double   masterPhaseSamples = 0.0;
        double   linkTargetSamples = -1.0;
        double   linkCaptureUs = 0.0;
        double   linkNowUs = 0.0;
        double   linkLoopPhaseBeats = 0.0;
        double   createAudioSamples = 0.0;
        double   createSpanSamples = 0.0;
        double   createMasterLen = 0.0;
        double   createPhaseSamples = 0.0;
        double   imposeAudioSamples = -1.0;
        double   imposeTargetSamples = -1.0;
        SaveStatus save;
        int      gridBeatIndex = -1;
        float    masterLenSamples = 0.0f;
        float    recordedBeats = 0.0f;
        bool     beatMarkValid = false;
        double   beatMarkBeat = 0.0;
        int      beatMarkIndex = -1;
        double   beatMarkMsToNext = 0.0;
        double   beatMarkLateMs = 0.0;
        bool     granulatorOn = false;
        bool     synthReady = false;
        bool     synthEngaged = false;
        bool     synthThreaded = false;
        float    synthPeak = 0.0f;
        int      synthVoices = 0;
        int      synthVoiceCap = 0;
        float    synthLoad = 0.0f;
        uint32_t synthShed = 0;
        uint32_t synthLate = 0;
        int synthDepth = 0;
        float synthLeastSpareUs = 0.0f;
        uint32_t synthHeldBack = 0;
        uint64_t synthArenaFallbacks = 0;
        int      playMode = 0;
        int      patternNotes = 0;
        int      patternPoints = 0;
        float    patternBeat = 0.0f;
        bool     patternStopped = false;
        uint32_t patternOnsets = 0;
        uint32_t patternDropped = 0;
        float    patternWorstLateSamples = 0.0f;
        uint64_t playedSamples = 0;
        uint64_t masterAboveKneeSamples = 0;
        uint64_t masterWouldClipSamples = 0;
        uint64_t cueWouldClipSamples = 0;
        uint64_t recordWouldClipSamples = 0;
        bool     mirrorBackingOff = false;
        bool     mirrorHostListening = true;
        uint64_t mirrorLostBlocks = 0;
        bool     streamsLinked = false;
        int      instrumentShape = 0;
        char     instrumentCapture[32] = {};
        char     instrumentPlayback[32] = {};
        double   blockOutputUs = 0.0;
        double   outputLatencyUs = 0.0;
        uint64_t stallReopens = 0;
        uint64_t reopenFailures = 0;
        uint64_t reprimes = 0;
        bool     synthInline = false;
        float    synthProbeP999Us = -1.0f;
        float    synthGraphP999Us = -1.0f;
        uint64_t synthInlineFallbacks = 0;
        uint32_t patternSkips = 0;
        uint32_t patternStacked = 0;
        uint64_t loopWholeSampleRenders = 0;
        uint32_t samplerDroppedEvents = 0;
        uint32_t samplerVoiceSteals = 0;
        uint32_t samplerVoiceCuts = 0;
        uint32_t samplerRefusedNotes = 0;
    };
    Telemetry snapshotTelemetry() const;
    Telemetry snapshotTelemetryWithoutBeatMark() const;
    int blockSizeSamples() const;

    static PerformanceStore* performances();
    static void setLatencyTrim(int samples);
    static bool dumpDebugTap(const char* path);

    Sampler* sampler() const;

    SurgeSynth* synth() const;

    NoteSequencer* sequencer() const;

    Lv2Host* homeFx() const;

private:
    AudioConfig cfg_;
};


int activeSampleRate();

}
#endif
