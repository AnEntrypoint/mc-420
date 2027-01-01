#ifndef ALOOP_PORTAL_FRAME_H
#define ALOOP_PORTAL_FRAME_H

#include <cstddef>
#include <cstdint>

namespace aloop {

constexpr const char* kPortalSocketPath = "/run/aloop/portal.sock";
constexpr uint32_t kPortalMagic = 0x3032344D;
constexpr uint16_t kPortalVersion = 5;
constexpr int kPortalLoopers = 20;
constexpr int kPortalDials = 8;
constexpr int kPortalInputs = 2;
constexpr uint8_t kPortalNoHold = 0xFF;
constexpr int kPortalMovePoints = 32;
constexpr uint8_t kPortalNoShelf = 0xFF;
constexpr uint16_t kPortalNoPlace = 0xFFFF;
constexpr uint8_t kPortalNoArrangement = 0xFF;

enum PortalComing : uint8_t {
    kPortalGathers = 1,
    kPortalWaitsForTheBar = 2,
    kPortalWaitsForTheDrop = 4,
    kPortalBuildLengths = 8,
};
constexpr uint8_t kPortalNoSurface = 0xFF;
constexpr int kPortalFirstInputDial = kPortalDials;
constexpr int kPortalLeds = 128;
constexpr size_t kPortalMaxEvents = 64;
constexpr size_t kPortalDatagramMax = 4096;

enum class PortalOp : uint8_t {
    Frame = 'F',
    Midi = 'M',
    Dial = 'D',
    ReleaseAll = 'R',
    AskApproval = 'A',
    CancelApproval = 'a',
    ReloadMap = 'U',
    ClockLead = 'L',
    Bluetooth = 'B',
    Keyboards = 'K',
    Nearby = 'N',
    SelfTest = 'S',
    Counters = 'C',
};

enum class PortalSelfTest : uint8_t { Look = 'l', Start = 's', Stop = 'x', Yes = 'y', No = 'n' };

enum PortalFlag : uint32_t {
    kPortalLinkSynced     = 1u << 0,
    kPortalUsbRecording   = 1u << 1,
    kPortalGranulator     = 1u << 2,
    kPortalSynthReady     = 1u << 3,
    kPortalSynthEngaged   = 1u << 4,
    kPortalShiftHeld      = 1u << 5,
    kPortalSustainLatch   = 1u << 6,
    kPortalGlitch         = 1u << 7,
    kPortalInput1Records  = 1u << 8,
    kPortalInput2Records  = 1u << 9,
    kPortalQuantAll       = 1u << 10,
    kPortalUndoAvailable  = 1u << 11,
    kPortalPatternExists  = 1u << 12,
    kPortalPatternStopped = 1u << 13,
    kPortalKeysMulti      = 1u << 14,
    kPortalTimelineValid  = 1u << 15,
    kPortalPhraseValid    = 1u << 16,
    kPortalPoolLocked     = 1u << 17,
    kPortalTooLoud        = 1u << 18,
    kPortalControllersCounted = 1u << 19,
};

enum class PortalBluetooth : uint8_t { Pair = 'p', Cancel = 'c', Passkey = 'k', Forget = 'f', Choose = 'o' };

enum class PortalApproval : uint8_t { None, Pending, Approved, Expired };
enum class PortalApprover : uint8_t { PageOrHand, Hand };
enum class PortalDialPage : uint8_t { Dub, DubShift, Build, Sampler, Cloud, Synth, SynthShift, Play, BuildHold, CloudHold, BigMoves, DubHold };

enum PortalLoopState : uint8_t {
    kPortalLoopRecording = 1,
    kPortalLoopPlaying   = 2,
    kPortalLoopContent   = 4,
};

#pragma pack(push, 1)
struct PortalLooper {
    uint8_t level;
    uint8_t volume;
    uint8_t state;
    uint8_t reserved;
    uint16_t beatsX64;
    uint16_t phaseStartX64;
};

struct PortalFrame {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    int64_t nowUs;

    int64_t anchorUs;
    double anchorBeat;
    double bpm;
    double phraseStartBeat;
    float phraseBeats;
    float outputLatencyUs;

    uint32_t flags;
    uint32_t xruns;
    uint32_t skippedFrames;
    uint32_t poolExhausted;
    uint16_t roundTripSamples;
    uint16_t sampleRateDiv100;
    uint8_t coreBusy[4];
    uint8_t inPeak;
    uint8_t outPeak;
    uint8_t masterPeak;
    uint8_t poolFree;
    uint8_t linkPeers;
    uint8_t saveState;
    uint8_t savePercent;
    uint8_t playMode;
    uint8_t shuffleMode;
    uint8_t gateMode;
    uint8_t fxBank;
    uint8_t dialPage;
    uint8_t synthVoices;
    uint8_t synthLoad;
    uint8_t controllers;
    uint8_t approval;
    uint8_t approvalSerial;
    uint8_t bleRadio;
    uint8_t blePairing;
    uint8_t bleLinks;
    uint8_t patternNotes;
    uint8_t dialsWithAMove;
    uint8_t surface;
    uint8_t surfacePage;
    uint16_t dial[kPortalDials];
    PortalLooper looper[kPortalLoopers];
    uint8_t led[kPortalLeds];
    char bleName[32];
    uint16_t inputDial[kPortalInputs];
    uint8_t inputPeak[kPortalInputs];
    char keyScale[20];
    char keyChord[16];
    uint8_t heldPads[16];
    uint8_t heldKeys[16];
    uint8_t held;
    uint8_t heldDials;
    uint16_t dialRest[kPortalDials];
    uint8_t turnedDial;
    uint8_t handTurns;
    uint8_t holdStays;
    uint8_t shelfFamily;
    uint32_t heldTargets;
    uint8_t move[kPortalDials][kPortalMovePoints];
    uint16_t shelfPlaces;
    uint8_t chosenSound;
    uint8_t chosenKit;
    char synthSound[11];
    char synthFamily[11];
    char synthDial[kPortalDials][11];
    uint16_t chosenPlace;
    uint8_t soundShape;
    uint8_t buildBarsX8;
    uint32_t loopsToTurn;
    uint8_t arrangementToCome;
    uint8_t coming;
    uint8_t sweetFrom;
    uint8_t sweetTo;
};

struct PortalKeyboard {
    uint8_t address[6];
    uint8_t addressType;
    uint8_t connected;
    char name[48];
};

struct PortalMidiEvent {
    int64_t atUs;
    uint8_t source;
    uint8_t mapped;
    uint8_t in[3];
    uint8_t out[3];
    char controller[32];
};
#pragma pack(pop)

static_assert(offsetof(PortalFrame, anchorUs) == 16, "the browser reads the frame by offset");
static_assert(offsetof(PortalFrame, dial) == 104 && offsetof(PortalFrame, led) == 280 && offsetof(PortalFrame, heldPads) == 482 && offsetof(PortalFrame, held) == 514 && offsetof(PortalFrame, dialRest) == 516 && offsetof(PortalFrame, move) == 540, "the bench on the lab MC-420 reads these places: the frame grows at its end, or kPortalVersion goes up");
static_assert(sizeof(PortalFrame) == 922, "the browser reads the frame by offset");
static_assert(sizeof(PortalMidiEvent) == 48, "the browser reads events by offset");
static_assert(sizeof(PortalFrame) + 1 + kPortalMaxEvents * sizeof(PortalMidiEvent) <= kPortalDatagramMax, "one datagram carries a frame and its events");

}

#endif
