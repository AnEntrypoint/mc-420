#include "midi.h"
#include "remote_midi.h"
#include "ble_board.h"
#include "ble_midi_central.h"
#include "ble_requests.h"
#include "controller_registry.h"
#include "passkey_pad.h"
#include "radio_pad.h"
#include "../portal/portal_hook.h"
#include "../portal/portal_surface.h"
#include "control_bind.h"
#include "control_file_watch.h"
#include "control_names.h"
#include "dial_names.h"
#include "grid_dispatch.h"
#include "deliberate_clear.h"
#include "input_edges.h"
#include "keyboard_clock.h"
#include "inject_server.h"
#include "input_delivery.h"
#include "looper_commands.h"
#include "midi_clock.h"
#include "own_sequencer_guard.h"
#include "receiver_transport.h"
#include "self_test.h"
#include "keyboard_link.h"
#include "keyboard_map.h"
#include "lab_keyboard.h"

#include <atomic>
#include "apc_grid.h"
#include "apc_leds.h"
#include "telemetry.h"
#include "../dsp/audio_thread.h"
#include "../dsp/sampler/sampler.h"
#include "../dsp/surge_synth.h"
#include "../link/link_bridge.h"

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <cstdlib>
#include <ctime>
#include <cmath>
#include <string>
#include <unordered_map>
#include <array>
#include <vector>
#include <algorithm>
#include <map>
#include <memory>
#include <mutex>
#include <cerrno>
#include <pthread.h>
#include <sched.h>

#if __has_include(<alsa/asoundlib.h>)
#include <alsa/asoundlib.h>
#include <poll.h>
#include "rawmidi_stamps.h"
#define ALOOP_HAVE_ALSA 1
#endif

#include <sys/eventfd.h>
#include <sys/random.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <unistd.h>
#include <fcntl.h>

namespace aloop {

static bool parseMidiKey(const std::string& s, bool& isNote, int& num, int& ch) {
    ch = -1;
    std::string body = s;
    auto dot = s.find('.');
    if (dot != std::string::npos) { ch = atoi(s.c_str() + dot + 1); body = s.substr(0, dot); }
    if (body.rfind("cc", 0) == 0)      { isNote = false; num = atoi(body.c_str() + 2); return true; }
    if (body.rfind("note", 0) == 0)    { isNote = true;  num = atoi(body.c_str() + 4); return true; }
    return false;
}


static unsigned msUntil(unsigned deadline, unsigned now) {
    const int left = (int)(deadline - now);
    return left > 0 ? (unsigned)left : 0;
}

static unsigned nowMs() {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (unsigned)(ts.tv_sec * 1000u + ts.tv_nsec / 1000000u);
}

static bool samplerPrepped(AudioThread* audio) {
    Sampler* s = audio ? audio->sampler() : nullptr;
    return s && s->chromaticLoaded();
}

static bool samplerDrumsLoaded(AudioThread* audio) {
    Sampler* s = audio ? audio->sampler() : nullptr;
    return s && s->drumLoadedCount() > 0;
}

static std::atomic<int> g_controlSurfaceCard{-1};
static std::atomic<uint64_t> g_midiEvents{0};
static std::atomic<uint64_t> g_midiInjected{0};
static std::atomic<uint32_t> g_midiInputMaxUs{0};
static std::atomic<uint32_t> g_midiLedMaxUs{0};
static std::atomic<uint64_t> g_midiLedDeferred{0};

int controlSurfaceCard() { return g_controlSurfaceCard.load(std::memory_order_relaxed); }

static std::mutex g_bleStatusLock;
static BleMidiStatus g_bleStatus;

BleMidiStatus bleMidiStatus() {
    std::lock_guard<std::mutex> lock(g_bleStatusLock);
    return g_bleStatus;
}

static void publishBleStatus(const BleMidiStatus& s) {
    std::unique_lock<std::mutex> lock(g_bleStatusLock, std::try_to_lock);
    if (!lock.owns_lock()) return;
    g_bleStatus = s;
    auto plain = [](char* c) { for (; *c; c++) if (*c == '"' || *c == '\\' || (unsigned char)*c < 0x20) *c = '_'; };
    plain(g_bleStatus.name);
    for (BleKeyboard& k : g_bleStatus.keyboards) plain(k.name);
}

MidiStats midiStats() {
    MidiStats m;
    m.injected = g_midiInjected.load(std::memory_order_acquire);
    m.events = g_midiEvents.load(std::memory_order_relaxed);
    m.maxInputUs = g_midiInputMaxUs.load(std::memory_order_relaxed);
    m.maxLedUs = g_midiLedMaxUs.load(std::memory_order_relaxed);
    m.ledDeferred = g_midiLedDeferred.load(std::memory_order_relaxed);
    return m;
}

void raiseMidiInputPriority(int audioPriority) {
    const int prio = std::min(audioPriority - 1, kMidiInputPriority);
    if (prio < 1) return;
    sched_param sp{};
    sp.sched_priority = prio;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0)
        fprintf(stderr, "[midi] SCHED_FIFO prio %d failed (need rtprio limit), MIDI input runs at normal priority\n", prio);
    else
        fprintf(stderr, "[midi] MIDI input thread SCHED_FIFO prio %d\n", prio);
}

constexpr int kBeatLeadMs = 30;

static int64_t monotonicMicros() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}
static int millisToNextBeat(const LinkBridge::BeatMark& bm, int capMs) {
    long ms = (long)((bm.nextBeatMicros - bm.nowMicros + 999) / 1000);
    if (ms < 1) ms = 1;
    if (ms > capMs) ms = capMs;
    return (int)ms;
}

static AudioThread::Telemetry telemetryOf(const AudioThread* audio) {
    return audio ? audio->snapshotTelemetryWithoutBeatMark() : AudioThread::Telemetry{};
}

static GridTelemetry gridTelemetryOf(const AudioThread::Telemetry& t) {
    return GridTelemetry{ t.looperWriteIdx, t.looperStateFlags, t.looperWrapLen, t.latencyBiasSamples, t.looperReadPos, monotonicRawMicros() };
}

static BeatPadClock beatPadClockFrom(const LinkBridge* link) {
    BeatPadClock c;
    if (!link) return c;
    const LinkBridge::BeatMark bm = link->beatMarkNow();
    if (!bm.valid || bm.bpm <= 1.0 || bm.nextBeatMicros <= bm.curBeatMicros) return c;
    c.live = true;
    c.bpm = bm.bpm;
    c.beatIndex = bm.index;
    c.nowMicros = bm.nowMicros;
    c.beatStartMicros = bm.curBeatMicros;
    c.beatLenMicros = bm.nextBeatMicros - bm.curBeatMicros;
    c.leadMicros = static_cast<int64_t>(kBeatLeadMs) * 1000;
    return c;
}


constexpr size_t kKeyboardRadioRoom = 400;
constexpr size_t kKeyboardMostQueued = 400;
constexpr int64_t kHoldShowsAfterMicros = 250000;
constexpr uint8_t kInputIsHeard = 85;
constexpr int64_t kKeyboardGoodbyeMicros = 40000;
constexpr int64_t kBleGoodbyeMicros = 1000000;
constexpr int64_t kKeyboardUsbRoomReturnsMicros = 1000;

static ClockTimeline clockTimelineOf(const LinkBridge* link) {
    ClockTimeline line;
    if (!link) return line;
    const LinkSnapshot s = link->audioRead();
    line.valid = s.phaseValid;
    line.beat = s.beat;
    line.atMicros = s.captureMicros;
    line.bpm = s.bpm;
    return line;
}

static uint8_t sevenBits(float value01) { return (uint8_t)std::lround(std::clamp(value01, 0.0f, 1.0f) * 127.0f); }

static unsigned freshSession() {
    uint16_t session = 0;
    if (getrandom(&session, sizeof session, GRND_NONBLOCK) != (ssize_t)sizeof session) session = (uint16_t)monotonicMicros();
    return session & 0x3FFF;
}

static void describeUndo(KeyboardView& v, const ApcGrid& grid) {
    const ApcGrid::Undoable undo = grid.newestUndo(true);
    v.undo = undo == ApcGrid::Undoable::LoopErase ? KeyboardUndo::LoopErase : undo == ApcGrid::Undoable::ClearAll ? KeyboardUndo::ClearAll
        : undo == ApcGrid::Undoable::Take ? KeyboardUndo::Take : undo == ApcGrid::Undoable::Other ? KeyboardUndo::Other : KeyboardUndo::Nothing;
    v.undoLoop = (uint8_t)(v.undo == KeyboardUndo::LoopErase ? grid.erasedLooper() : v.undo == KeyboardUndo::Take ? grid.finishedTake() : 0);
}

static int momentKeysOn(const ControllerProfile& profile) { return &profile == &midiInterfaceProfile() ? kNoKeys : firstLowKeyOf(profile); }

static KeyboardView screenView(ApcGrid& grid, ParamStore& ps, AudioThread* audio, const PortalFrame& f, const AudioThread::Telemetry& t, const DeliberateClear& clear, const int* levelSlots, LoopOutlines<KeyboardView::kLoops>& outlines) {
    KeyboardView v;
    const bool valid = f.flags & kPortalTimelineValid, hasPhrase = f.flags & kPortalPhraseValid;
    const double beatNow = valid ? f.anchorBeat + (double)(f.nowUs - f.anchorUs) * f.bpm / 60e6 : 0.0;
    const bool follows = clockReceiverCount().load(std::memory_order_relaxed) > 0;
    v.flags = (uint8_t)((valid ? KeyboardView::kTempoValid : 0) | (f.flags & kPortalLinkSynced ? KeyboardView::kBeatShared : 0)
        | (follows ? KeyboardView::kKoFollows : 0) | (clockReceiversRun() ? KeyboardView::kKoRuns : 0)
        | (koGetsOurClock().load(std::memory_order_relaxed) ? KeyboardView::kKoHasOurClock : 0));
    v.bpm = f.bpm;
    if (f.inPeak >= kInputIsHeard) grid.takesHear(kHoldsInput);
    if (hasPhrase) {
        v.phraseBeats = (int)std::lround(f.phraseBeats);
        v.phrasePosition = portalWrapped(beatNow - f.phraseStartBeat, f.phraseBeats);
    }
    v.save = t.save.running() ? 1 : t.save.state == PerformanceSave::Failed ? 2 : 0;
    v.savedPlaces = grid.savedPerformances();
    v.gateMode = grid.liveIsAutomated() ? 1 : 0;
    const int soundNumber = soundNumberOf(grid.chosenSound());
    v.sound = soundNumber >= 0 ? (uint8_t)soundNumber : KeyboardView::kNoneChosen;
    v.kit = grid.chosenKit().there() ? (uint8_t)kitNumberOf(grid.chosenKit()) : KeyboardView::kNoneChosen;
    v.switches = (uint8_t)((grid.quantAllBeats() ? KeyboardView::kAnyWholeBeat : 0) | (grid.inputRecordable(0) ? KeyboardView::kInput1Processed : 0) | (grid.inputRecordable(1) ? KeyboardView::kInput2Processed : 0));
    for (int n = 0; n < KeyboardView::kLoops; n++) {
        KeyboardView::Loop& loop = v.loops[(size_t)n];
        loop.state = grid.looperFinishing(n) ? KeyboardLoop::Finishing : grid.looperRecording(n) ? KeyboardLoop::Records
            : !grid.looperHasContent(n) ? KeyboardLoop::Empty : grid.looperPlaying(n) ? KeyboardLoop::Plays : KeyboardLoop::Muted;
        loop.volume = levelSlots[n] < 0 ? 127 : sevenBits(ps.getBySlot(levelSlots[n], 1.0f));
        loop.holds = grid.looperHolds(n);
        if (loop.state == KeyboardLoop::Records || loop.state == KeyboardLoop::Finishing) {
            loop.position = t.looperRec[n] && valid ? (double)t.looperWriteIdx[n] / activeSampleRate() * f.bpm / 60.0 : 0.0;
        } else if (loop.state != KeyboardLoop::Empty && f.looper[n].beatsX64) {
            loop.beats = f.looper[n].beatsX64 / 64.0;
            loop.position = portalWrapped(beatNow - f.looper[n].phaseStartX64 / 64.0, loop.beats);
        }
        if (loop.state == KeyboardLoop::Records) outlines.forget(n);
        else if (loop.state == KeyboardLoop::Plays && valid) outlines.hears(n, loop.beats, loop.position, 20.0f * std::log10(std::max(t.looperLevel[n], 1e-6f)), t.looperVol[n]);
        else outlines.pauses(n);
        v.outlines[(size_t)n] = outlines.of(n);
        const double finishesAt = grid.looperFinishesAtSamples(n);
        if (loop.state == KeyboardLoop::Finishing && v.pending == KeyboardPending::Nothing) {
            v.pending = KeyboardPending::LoopFinishes;
            v.pendingLoop = (uint8_t)n;
            v.pendingBeats = std::max(0.0, finishesAt - (double)t.looperWriteIdx[n]) / activeSampleRate() * f.bpm / 60.0;
        }
    }
    v.limits = t.masterPeak > 1.0f;
    const int touched = grid.touchedLooper(), page = grid.stationPage();
    Sampler* const sampler = audio ? audio->sampler() : nullptr;
    Lv2Host* const homeFx = audio ? audio->homeFx() : nullptr;
    const bool hasPattern = t.patternNotes > 0 || t.patternPoints > 0;
    for (int dial = 0; dial < kDialsNamed; dial++) {
        v.values[(size_t)dial] = sevenBits(dial == 0 ? grid.playedDialValue(dial, ps, sampler, homeFx) : grid.dialValueBesideTheInputs(dial, ps, sampler, homeFx));
    }
    v.values[8] = sevenBits(ps.get("fx/lpslope"));
    v.values[9] = sevenBits(grid.allLoopsVolume());
    v.values[10] = touched < 0 ? 0 : v.loops[(size_t)touched].volume;
    v.values[11] = sevenBits(ps.get("drums/level", 1.0f));
    v.name(KeyboardView::kDialPageName, grid.heldLoop() >= 0 ? padNameOnAScreen((uint8_t)kApcLooperNote(grid.heldLoop())).c_str() : dialPageName(grid.heldPage() >= 0 ? grid.heldPage() : page, hasPattern));
    v.name(KeyboardView::kSoundName, grid.synthSoundName());
    v.name(KeyboardView::kFamilyName, grid.synthFamilyName());
    v.lendsDials = grid.heldPage() >= 0 || grid.heldInput() >= 0;
    for (int p = 0; p < KeyboardView::kHeldPages; p++)
        for (int dial = 0; dial < kFxKnobCount; dial++)
            if (!ApcGrid::holdDialThere(ApcGrid::kBigMovesPage + p, dial)) v.heldDialsMissing[(size_t)p] |= (uint8_t)(1u << dial);
    static_assert(KeyboardView::kSynthLengthNumber == synthpatch::Length);
    for (int n = 0; n < KeyboardView::kSynthValues; n++) {
        const int number = KeyboardView::synthNumber(n);
        if (grid.synthThere(number)) v.synth[(size_t)n] = sevenBits(grid.synthParameter(number));
        else v.synthMissing |= 1ull << n;
        if (grid.synthParameterHasAMove(number)) v.synthWithAMove |= 1ull << n;
    }
    v.dialsWithAMove = grid.keyboardDialsWithAMove();
    v.synthTurnedLast = grid.synthParameterTurnedLast();
    if (v.synthTurnedLast >= 0) {
        const auto text = grid.synthParameterText(v.synthTurnedLast);
        std::copy_n(text.begin(), std::min(text.size(), v.synthText.size() - 1), v.synthText.begin());
    }
    const ApcGrid::EraseHold erase = grid.eraseHold(nowMs());
    if (clear.clearsWhenDue()) {
        const int64_t held = DeliberateClear::kHoldMicros - (clear.dueMicros() - monotonicRawMicros());
        if (held >= kHoldShowsAfterMicros) {
            v.hold = KeyboardHold::ClearsAll;
            v.heldMicros = held;
            v.holdNeedsMicros = DeliberateClear::kHoldMicros;
        }
    } else if (erase.looper >= 0 && (int64_t)erase.heldMs * 1000 >= kHoldShowsAfterMicros) {
        v.hold = KeyboardHold::ErasesLoop;
        v.heldLoop = (uint8_t)erase.looper;
        v.heldMicros = (int64_t)erase.heldMs * 1000;
        v.holdNeedsMicros = (int64_t)erase.needsMs * 1000;
    }
    describeUndo(v, grid);
    return v;
}

static void followPartnerTempo(ApcGrid& grid, LinkBridge* link, double newBpm, double bpm, bool plays) {
    if (!link || !plays) {
        grid.partnerKeepsTempo(false);
        return;
    }
    const LinkSnapshot session = link->audioRead();
    const bool clockRuns = clockReceiversRun();
    const bool mayTakeIt = grid.isEmpty() && !session.synced && !clockRuns;
    if (mayTakeIt && newBpm > 0.0 && std::fabs(session.bpm - newBpm) > 0.05) {
        link->imposeTempo(newBpm);
        link->resetTempoAuthority();
    }
    grid.partnerKeepsTempo(mayTakeIt || std::fabs(session.bpm - bpm) < 0.5);
}

#ifdef ALOOP_HAVE_ALSA
class LedBatch {
public:
    explicit LedBatch(snd_rawmidi_t* out) : out_(out) {}

    bool add(const uint8_t* bytes, size_t len) {
        if (!roomKnown_) {
            room_ = roomIn(out_);
            roomKnown_ = true;
        }
        if (len > room_ || writeFailed_ || (used_ + len > sizeof pending_ && !drain())) {
            room_ = 0;
            deferred_ = true;
            g_midiLedDeferred.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        memcpy(pending_ + used_, bytes, len);
        used_ += len;
        room_ -= len;
        return true;
    }

    bool finish() {
        drain();
        return !deferred_ && !writeFailed_;
    }

    bool writeFailed() const { return writeFailed_; }

private:
    static size_t roomIn(snd_rawmidi_t* out) {
        snd_rawmidi_status_t* st;
        snd_rawmidi_status_alloca(&st);
        if (snd_rawmidi_status(out, st) < 0) return 0;
        return snd_rawmidi_status_get_avail(st);
    }

    bool drain() {
        if (!used_) return true;
        if (snd_rawmidi_write(out_, pending_, used_) != (ssize_t)used_) writeFailed_ = true;
        used_ = 0;
        return !writeFailed_;
    }

    snd_rawmidi_t* out_;
    size_t room_ = 0;
    bool roomKnown_ = false;
    bool deferred_ = false;
    bool writeFailed_ = false;
    size_t used_ = 0;
    uint8_t pending_[512];
};
#endif

static std::unordered_map<uint32_t, std::string>& controlMap() {
    static std::unordered_map<uint32_t, std::string> map;
    return map;
}

static std::array<int16_t, kMidiKeyCount>& controlSlotOfKey() {
    static std::array<int16_t, kMidiKeyCount> slots = [] {
        std::array<int16_t, kMidiKeyCount> unbound{};
        unbound.fill(-1);
        return unbound;
    }();
    return slots;
}

static std::atomic<bool> g_paramsBound{false};

void bindControlParams(ParamStore& ps) {
    std::unordered_map<uint32_t, std::string>& map = controlMap();
    map.clear();
    const char* mapPath = "/etc/aloop-controls.conf";
    FILE* mf = fopen(mapPath, "r");
    if (!mf) mf = fopen("config/controls.conf", "r");
    if (mf) {
        char line[256];
        while (fgets(line, sizeof line, mf)) {
            char midi[64], target[128];
            if (line[0] == '#' || line[0] == '\n') continue;
            if (sscanf(line, " %63s %127s", midi, target) == 2) {
                bool isNote; int num, ch;
                if (parseMidiKey(midi, isNote, num, ch))
                    map[controlMapKey(isNote, num)] = target;
            }
        }
        fclose(mf);
        fprintf(stderr, "[midi] loaded %zu control bindings from %s\n", map.size(), mapPath);
    } else {
        fprintf(stderr, "[midi] no control map — controls unbound until %s exists\n", mapPath);
    }

    static const std::unordered_map<std::string, float> kFxDefaults = {
        {"fx/hp",      0.0f},
        {"fx/lpres",   0.0f},
        {"fx/lp",      1.0f},
        {"fx/lpslope", 0.0f},
        {"fx/reverb",  0.0f},
        {"fx/delay",   0.0f},
        {"fx/time",    0.5f},
        {"fx/pitch",   0.0f},
    };
    bindControls(ps, map, kFxDefaults, controlSlotOfKey().data());
    ApcGrid::bindAll(ps);
    g_paramsBound.store(true, std::memory_order_release);
}

void runMidiLoop(ParamStore& ps, const char* device, AudioThread* audio, LinkBridge* link, const std::atomic<bool>& run) {
    if (!g_paramsBound.load(std::memory_order_acquire)) bindControlParams(ps);

#ifdef ALOOP_HAVE_ALSA
    const std::array<int16_t, kMidiKeyCount>& slotOfKey = controlSlotOfKey();
    const auto gridOnHeap = std::make_unique<ApcGrid>();
    ApcGrid& grid = *gridOnHeap;
    ApcLeds leds;
    uint8_t ledShadow[128] = {};
    bool ledShadowValid[128] = {};
    uint64_t ledShadowGeneration = 1;
    bool fullRefreshOwed = true;
    bool pollSetStale = true;
    PasskeyPad passkeyPad;
    PortalSurface& portal = portalSurface();
    auto ledWrite = [&](int note, uint8_t vel) -> bool {
        if (note < 0 || note > 127) return false;
        if (passkeyPad.active() && PasskeyPad::covers(note)) vel = passkeyPad.light(note);
        portal.noteLed(note, vel);
        if (!ledShadowValid[note] || ledShadow[note] != vel) ledShadowGeneration++;
        ledShadow[note] = vel;
        ledShadowValid[note] = true;
        return true;
    };
    InjectServer injected;
    if (injected.listenOn(9401)) {
        fprintf(stderr, "[midi] injection socket listening on tcp/9401 (synthetic MIDI bytes for scripted reproduction; loopback and wired links as before, a Wi-Fi link must send the [remote] token as its first line%s)\n",
                remoteToken().off() ? ", and the token is switched off so Wi-Fi links are refused" : "");
    }

    struct Surface {
        snd_rawmidi_t* in = nullptr;
        snd_rawmidi_t* out = nullptr;
        int card = -1;
        char dev[24] = {0};
        char statPath[32] = {0};
        int nfds = 0;
        int probeFd = -1;
        uint64_t settledLedGeneration = 0;
        bool known = false;
        bool stamped = false;
        int source = InputEdges::kNoSource;
        const ControllerProfile* profile = nullptr;
        std::unique_ptr<ControllerSurface> logic;
        std::unique_ptr<OwnSequencerGuard> guard;
        KeyboardClock clock;
        KeyboardLink linkToKeyboard;
        LoneTap shiftTap;
        MidiParser parser;
    };
    std::vector<std::unique_ptr<Surface>> surfaces;
    const auto edgesOnHeap = std::make_unique<InputEdges>();
    InputEdges& edges = *edgesOnHeap;
    const auto frameNow = [] { return flightFrame().load(std::memory_order_relaxed); };
    pressesInFlight().open(flightPath("presses"), FlightRing::kPressesKept, (uint32_t)activeSampleRate());
    pressesInFlight().note(flightRecord(frameNow(), FlightKind::Began, 0));
    const auto noteHandled = [&](FlightKind cause, int64_t rawMicros) { pressesInFlight().note(handledRecord(frameNow(), cause, rawMicros)); };
    const auto noteOpened = [&](int opened, FlightDoor door, int firstMomentKey, bool onlyPlaces) { pressesInFlight().note(sourceRecord(frameNow(), FlightKind::SourceOpens, opened, door, firstMomentKey, onlyPlaces)); };
    std::vector<int> closedSources;
    const bool autoDevice = !device || !strcmp(device, "auto");
    bool idleLogged = false;

    auto sendTo = [](snd_rawmidi_t* out, const uint8_t* bytes, size_t n) -> bool {
        return out && snd_rawmidi_write(out, bytes, n) == (ssize_t)n;
    };
    struct BleSurface {
        int source = InputEdges::kNoSource;
        const ControllerProfile* profile = nullptr;
        std::string taughtAs;
        std::unique_ptr<ControllerSurface> logic;
        std::unique_ptr<OwnSequencerGuard> guard;
        KeyboardClock clock;
        KeyboardLink linkToKeyboard;
        LoneTap shiftTap;
        bool lightsAreOurs = false;
        bool fromTheLab = false;
    };
    auto finishesARecording = [&grid](const ControllerSurface& logic, const MidiMsg& pad) {
        ControllerSurface asked = logic;
        MidiMsg mapped[ControllerSurface::kMaxOut];
        if (asked.map(pad, mapped) != 1 || !isNoteType(mapped[0].type) || mapped[0].channel != kApcPadChannel) return false;
        for (int looper = 0; looper < kLooperCount; looper++) if (grid.looperRecording(looper) && kApcLooperNote(looper) == mapped[0].d1) return true;
        return false;
    };
    ModesAcrossLinks modesAcrossLinks;
    const auto bleSurfacesOnHeap = std::make_unique<std::array<BleSurface, kMaxBleLinks>>();
    std::array<BleSurface, kMaxBleLinks>& bleSurfaces = *bleSurfacesOnHeap;
    auto resumeModes = [&](const ControllerProfile& profile, OwnSequencerGuard& guard) {
        if (!profile.hasItsOwnSynthMode) return;
        for (const auto& s : surfaces) if (s->in && s->profile == &profile) { guard.shareModes(s->guard->twoModes()); return; }
        for (const BleSurface& b : bleSurfaces) if (b.guard && b.guard.get() != &guard && b.profile == &profile) { guard.shareModes(b.guard->twoModes()); return; }
        modesAcrossLinks.resume(profile, guard, monotonicRawMicros());
    };
    std::map<const ControllerProfile*, int> lastPageOf;
    auto closeSurface = [&](Surface& s, const char* why) {
        lastPageOf[s.profile] = s.logic->page();
        modesAcrossLinks.leave(*s.profile, *s.guard, monotonicRawMicros());
        fprintf(stderr, "[midi] %s (%s) %s\n", s.dev, s.profile->name, why);
        if (s.out && s.profile->exitLen) sendTo(s.out, s.profile->exit, s.profile->exitLen);
        if (s.in) snd_rawmidi_close(s.in);
        if (s.out) snd_rawmidi_close(s.out);
        s.in = nullptr; s.out = nullptr;
        if (s.source != InputEdges::kNoSource) closedSources.push_back(s.source);
        s.source = InputEdges::kNoSource;
    };
    auto openSurface = [&](const char* dev, int card, const ControllerProfile& profile, bool known) -> bool {
        snd_rawmidi_t* in = nullptr;
        snd_rawmidi_t* out = nullptr;
        const bool outputLeftForClock = !known;
        if (outputLeftForClock || snd_rawmidi_open(&in, &out, dev, SND_RAWMIDI_NONBLOCK) < 0) {
            in = nullptr; out = nullptr;
            if (snd_rawmidi_open(&in, nullptr, dev, SND_RAWMIDI_NONBLOCK) < 0) return false;
        }
        auto s = std::make_unique<Surface>();
        s->in = in; s->out = out; s->card = card; s->known = known; s->profile = &profile;
        s->stamped = readsKernelStamps(in);
        s->source = edges.open();
        snprintf(s->dev, sizeof s->dev, "%s", dev);
        if (card >= 0) snprintf(s->statPath, sizeof s->statPath, "/dev/snd/midiC%dD0", card);
        s->logic = std::make_unique<ControllerSurface>(profile);
        s->guard = std::make_unique<OwnSequencerGuard>(profile);
        resumeModes(profile, *s->guard);
        s->guard->finishesRecordings([&finishesARecording, logic = s->logic.get()](const MidiMsg& pad) { return finishesARecording(*logic, pad); });
        grid.firstMovesAreOnlyPlaces(s->source);
        grid.momentKeysOf(s->source, momentKeysOn(profile));
        noteOpened(s->source, FlightDoor::Cable, momentKeysOn(profile), true);
        s->logic->resumePage(lastPageOf[&profile]);
        int n = snd_rawmidi_poll_descriptors_count(in);
        s->nfds = n > 0 ? n : 0;
        if (s->nfds > 0) {
            struct pollfd one{};
            snd_rawmidi_poll_descriptors(in, &one, 1);
            s->probeFd = one.fd;
        }
        if (out && profile.initLen) sendTo(out, profile.init, profile.initLen);
        fprintf(stderr, "[midi] reading %s (%s profile%s, %s)%s\n", s->dev, profile.name,
                profile.witnessed ? "" : ", unwitnessed table", profile.layout,
                out ? (profile.led.proto == LedProto::None ? " + MIDI OUT (this profile drives no LEDs)" : " + LED feedback")
                    : " (no MIDI OUT on this port: no LED feedback)");
        surfaces.push_back(std::move(s));
        pollSetStale = true;
        return true;
    };
    auto eraseClosedSurfaces = [&]() {
        const size_t before = surfaces.size();
        surfaces.erase(std::remove_if(surfaces.begin(), surfaces.end(), [](const std::unique_ptr<Surface>& s) { return !s->in; }), surfaces.end());
        if (surfaces.size() == before) return false;
        pollSetStale = true;
        return true;
    };
    auto cardOpen = [&](int card) {
        for (auto& s : surfaces) if (s->card == card) return true;
        return false;
    };
    auto publishSurfaceCard = [&]() {
        int card = -1;
        for (auto& s : surfaces) if (s->known) { card = s->card; break; }
        if (g_controlSurfaceCard.exchange(card, std::memory_order_relaxed) != card) wakeClockPorts();
    };
    auto scan = [&]() {
        eraseClosedSurfaces();
        std::vector<int> cards = controlCardsToBind(ko2DeviceMatchConfig());
        int wantSub = -1;
        if (!autoDevice) {
            int want = -1;
            sscanf(device, "hw:%d", &want);
            cards.erase(std::remove_if(cards.begin(), cards.end(), [want](int c) { return c != want; }), cards.end());
            if (sscanf(device, "hw:%*d,%*d,%d", &wantSub) != 1) wantSub = -1;
        }
        if (cards.empty()) {
            if (!idleLogged) {
                if (autoDevice) fprintf(stderr, "[midi] no controller with a profile and no MIDI interface present -- control reader idle, nothing read\n");
                else fprintf(stderr, "[midi] midi_device %s is not a controller with a profile or a MIDI interface -- control reader idle, nothing read\n", device);
                idleLogged = true;
            }
            publishSurfaceCard();
            return;
        }
        idleLogged = false;
        for (int card : cards) {
            if (cardOpen(card)) continue;
            const ControllerProfile* found[kMaxProfilesPerCard] = {};
            const size_t n = profilesForCard(card, found, kMaxProfilesPerCard);
            for (size_t i = 0; i < n; i++) {
                if (wantSub >= 0 && found[i]->subdevice != wantSub) continue;
                char dev[24];
                snprintf(dev, sizeof dev, "hw:%d,0,%d", card, found[i]->subdevice);
                openSurface(dev, card, *found[i], found[i] != &midiInterfaceProfile());
            }
        }
        publishSurfaceCard();
    };

    const bool bluetoothBoard = boardHasBluetoothMidi();
    BleMidiConfig bleConfig = bleMidiConfig();
    bleConfig.enabled = bleConfig.enabled && bluetoothBoard;
    RadioPad radio(bleConfig.enabled);
    LinuxBleKernel bleKernel;
    const auto bleOnHeap = std::make_unique<BleMidiCentral>(bleKernel, bleSettingsOf(bleConfig, bleNameHasProfile, blePasskeyByName));
    BleMidiCentral& ble = *bleOnHeap;
    BleBondWriter bleWriter;
    ble.attachWriter(&bleWriter);
    if (bleConfig.enabled) {
        std::string from;
        const bool remembered = loadBleBonds(ble.bonds(), &from);
        if (remembered) fprintf(stderr, "[ble-midi] %d remembered keyboard(s) from %s\n", ble.bonds().size(), from.c_str());
        if (!remembered) bleWriter.seekOnDrive();
        else if (from == kBleRuntimeStore) bleWriter.save(ble.bonds().serialize());
        ble.start(monotonicRawMicros());
    } else if (bluetoothBoard) {
        fprintf(stderr, "[ble-midi] off: [bluetooth] ble_midi = off\n");
    }
    auto observeRadioPad = [&](const MidiMsg& m) {
        const bool press = m.type == kNoteOn && m.d2 > 0;
        const bool release = m.type == kNoteOff || (m.type == kNoteOn && m.d2 == 0);
        const bool radioPadNote = m.channel == 0 && m.d1 == kApcPadAutomation;
        const bool endsPairing = blePairingUnderway(ble.pairing());
        if (radioPadNote && press && (grid.shiftHeld() || endsPairing)) radio.press(nowMs(), endsPairing);
        else if (radioPadNote && release) radio.release();
        else if (press) radio.interrupt();
    };
    auto wakeWifi = [&]() {
        mkdir("/run/aloop", 0755);
        const int fd = open("/run/aloop/radio-wake", O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
        if (fd >= 0) close(fd);
        fprintf(stderr, "[radio] SHIFT and the radio pad held 1 s: Wi-Fi wake %s\n", fd >= 0 ? "asked for (/run/aloop/radio-wake)" : "could not be written");
    };
    unsigned blePairingSeen = 0;
    int radioLightShown = kRadioLightNone;
    auto serviceRadio = [&](unsigned n) {
        switch (radio.poll(n)) {
        case RadioRequest::WakeWifi: wakeWifi(); break;
        case RadioRequest::PairBluetooth: ble.requestPairing(monotonicRawMicros()); break;
        case RadioRequest::CancelPairing: ble.cancelPairing(); break;
        case RadioRequest::None: break;
        }
        if (ble.pairingChanges() != blePairingSeen) {
            blePairingSeen = ble.pairingChanges();
            passkeyPad.show(ble.pairing() == BlePairing::NeedsPasskey);
            leds.invalidate();
            fullRefreshOwed = true;
            publishBleStatus(ble.status());
            if (ble.pairing() == BlePairing::Paired || ble.pairing() == BlePairing::Failed) radio.showResult(ble.pairing() == BlePairing::Paired, n);
        }
        const int light = portal.approval() == PortalApproval::Pending ? (int)(portal.approvalArmed() ? kLedGreen : kLedGreenBlink) : radio.light(n, ble.pairing());
        if (light != radioLightShown) {
            radioLightShown = light;
            leds.showRadioLight(light);
            fullRefreshOwed = true;
        }
    };

    auto passkeyPadTakes = [&](const MidiMsg& m) {
        if (m.channel != 0 || !isNoteType(m.type) || !PasskeyPad::covers(m.d1)) return false;
        const bool pressed = messagePressed(m);
        if (pressed ? !passkeyPad.active() : !passkeyPad.takesRelease(m.d1)) return false;
        uint32_t passkey = 0;
        if (pressed && passkeyPad.press(m.d1, passkey)) ble.enterPasskey(passkey, monotonicRawMicros());
        leds.invalidate();
        fullRefreshOwed = true;
        return true;
    };

    PortalApprover pressedFrom = PortalApprover::Hand;
    auto withoutHands = [&](auto&& deliverThem) {
        pressedFrom = PortalApprover::PageOrHand;
        deliverThem();
        pressedFrom = PortalApprover::Hand;
    };
    auto dialTurnedBy = [&grid, &ps](const MidiMsg& m) {
        if (m.type != kControlChange || m.channel != kApcPadChannel) return -1;
        const auto* const knob = std::find(std::begin(kFxKnobCcNumbers), std::end(kFxKnobCcNumbers), (int)m.d1);
        if (knob != std::end(kFxKnobCcNumbers)) return (int)(knob - std::begin(kFxKnobCcNumbers));
        if (m.d1 == kApcAbsolutePitchCc && grid.heldRow() && MomentaryDials::there(*grid.heldRow(), kDialThePitchKnobTurns, ps)) return kDialThePitchKnobTurns;
        const DialTurn turn = dialTurnOf(m);
        return turn.set == DialSet::None ? -1 : turn.dial;
    };
    auto showHandTurn = [&](int dial) { if (grid.heldRow() && dial >= 0) portal.handTurned((uint8_t)dial); };
    auto dispatch = [&](const MidiMsg& msg) {
        if (isNoteType(msg.type)) portal.notePressed(msg.channel, msg.d1, messagePressed(msg));
        portal.approvalSees(msg.type, msg.channel, msg.d1, msg.d2, kApcPadAutomation, pressedFrom);
        if (passkeyPadTakes(msg)) return;
        observeRadioPad(msg);
        fullRefreshOwed = true;
        g_midiEvents.fetch_add(1, std::memory_order_relaxed);
        dispatchGridMessage(grid, msg, nowMs(), ps, link, audio, slotOfKey.data());
        showHandTurn(dialTurnedBy(msg));
    };
    auto deliver = [&](int source, const MidiMsg& msg, int lane = InputEdges::kKeyLane) {
        if (selfTest().takes(msg)) return;
        pressesInFlight().note(touchRecord(frameNow(), source, msg, lane, monotonicRawMicros() - currentPressMicros(), grid.followsTheMap()));
        grid.fadersAreOf(source);
        deliverInput(edges, grid, source, msg, lane, nowMs(), dispatch);
        noteHandled(FlightKind::Touch, currentPressMicros());
    };
    const auto playOneBeat = [&](int note, bool down) {
        Sampler* const sampler = audio ? audio->sampler() : nullptr;
        if (sampler) sampler->pushEvent(down ? Sampler::EV_NOTE_ON : Sampler::EV_NOTE_OFF, note, down ? 100 : 0);
    };
    const auto selfTestFacts = [&](unsigned atMs, const AudioThread::Telemetry& t) {
        SelfTestFacts f;
        f.nowMs = atMs;
        f.rawMicros = monotonicRawMicros();
        f.samplesPlayed = t.audioSampleCount;
        f.sampleRate = (double)activeSampleRate();
        f.missedBlocks = t.xruns;
        f.outPeak = t.outPeak;
        f.poolLocked = t.poolLocked;
        f.poolChunks = t.poolChunks;
        f.poolFreeChunks = t.poolFreeChunks;
        f.poolRefusals = t.poolExhausted;
        f.linkRuns = link != nullptr;
        f.linkPeers = t.linkPeers;
        f.drumsLoaded = samplerDrumsLoaded(audio);
        for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) f.somethingPlays = f.somethingPlays || t.looperHasContent[lp] || t.looperRec[lp];
        for (const auto& s : surfaces) {
            if (!s->in) continue;
            f.controllerIsThere = true;
            f.controllerHasTheFullGrid = f.controllerHasTheFullGrid || (s->profile->passthrough && *s->profile->usbIds);
        }
        return f;
    };
    auto letHoldsRunOut = [&](unsigned atMs, const AudioThread::Telemetry& t) {
        const uint64_t before = pressesInFlight().written();
        const int64_t begun = monotonicRawMicros();
        grid.pollHolds(atMs, gridTelemetryOf(t), ps, link, audio);
        if (pressesInFlight().written() != before) noteHandled(FlightKind::HoldRanOut, begun);
    };
    const ControllerProfile* lastPlayedOn = nullptr;
    auto publishShownSurface = [&]() {
        const ControllerSurface* shown = nullptr;
        auto offer = [&](const ControllerSurface* logic) { if (logic && (!shown || &logic->profile() == lastPlayedOn)) shown = logic; };
        for (const auto& s : surfaces) if (s->in) offer(s->logic.get());
        for (const BleSurface& b : bleSurfaces) offer(b.logic.get());
        const auto* const found = std::find_if(std::begin(kProfiles), std::end(kProfiles), [shown](const ControllerProfile& p) { return shown && &p == &shown->profile(); });
        portal.publishSurface(found == std::end(kProfiles) ? kPortalNoSurface : (uint8_t)(found - std::begin(kProfiles)), shown ? (uint8_t)shown->page() : 0);
    };
    auto publishShownHold = [&]() {
        const HoldRow* const row = grid.heldRow();
        uint8_t there = 0;
        for (int d = 0; row && d < kPortalDials; d++) {
            if (MomentaryDials::there(*row, d, ps)) there |= (uint8_t)(1u << d);
            portal.publishRest(d, grid.heldDialRest(d, ps));
        }
        const bool automation = row && row->held == Hold::Automation;
        const uint8_t repeating = row && !row->returns ? grid.dialsWithAMove() : 0;
        for (int d = 0; d < kPortalDials; d++)
            for (int p = 0; (repeating >> d & 1) && p < kPortalMovePoints; p++) portal.publishMovePoint(d, p, grid.heldMoveAt(d, (float)p / (float)(kPortalMovePoints - 1)));
        portal.publishTargets(automation ? grid.automationTargets() : grid.loopsInHand(), automation && !grid.automationIsHeld());
        uint16_t onTheShelf = 0;
        const auto shelf = grid.shelfInHand();
        for (int place = 0; shelf && place < (*shelf == Hold::Live ? kSoundsInAFamily : kKitsInAFamily); place++) {
            const auto light = grid.shelfLight(kApcLooperNote((kApcRows - 1 - place / kShelfPlacesInAKind) * kShelfPlacesInAKind + place % kShelfPlacesInAKind));
            if (light == ApcGrid::ShelfLight::There || light == ApcGrid::ShelfLight::Chosen) onTheShelf |= (uint16_t)(1u << place);
        }
        auto numberOr = [](int number) { return number < 0 ? kPortalNoShelf : (uint8_t)number; };
        portal.publishShelf(shelf ? (uint8_t)grid.familyInHand(*shelf) : kPortalNoShelf, onTheShelf, numberOr(soundNumberOf(grid.chosenSound())), numberOr(kitNumberOf(grid.chosenKit())));
        portal.publishHold(row ? (uint8_t)(row - kHoldTable) : kPortalNoHold, there);
        const int place = soundPlaceOf(grid.chosenSound());
        portal.publishSoundPlace(place < 0 ? kPortalNoPlace : (uint16_t)place, (uint8_t)grid.soundShape());
        uint32_t turns = 0;
        for (int lp = 0; lp < kLooperCount; lp++) if (grid.landingIsChosen() && grid.looperHasContent(lp) && grid.looperPlaysAfterTheLanding(lp) != grid.looperPlaying(lp)) turns |= 1u << lp;
        const uint8_t coming = (uint8_t)((grid.landingGathers() ? kPortalGathers : 0) | (grid.landingWaits() ? grid.buildRuns() ? kPortalWaitsForTheDrop : kPortalWaitsForTheBar : 0) | (grid.buildLengthsAreOffered() ? kPortalBuildLengths : 0));
        portal.publishComing(turns, grid.presetOfTheLanding() < 0 ? kPortalNoArrangement : (uint8_t)grid.presetOfTheLanding(), coming, (uint8_t)std::min(255.0, std::ceil(grid.buildBarsLeft() * 8.0)));
    };
    DeliberateClear deliberateClear;
    auto bringToBase = [&](int source, const MidiMsg& aimed) {
        Sampler* const sampler = audio ? audio->sampler() : nullptr;
        Lv2Host* const homeFx = audio ? audio->homeFx() : nullptr;
        const DialTurn turn = dialTurnOf(aimed);
        if (aimed.channel == kMapSynthChannel) grid.synthParameterToBase(aimed.d1);
        else if (turn.set == DialSet::Played) grid.playedDialToBase(turn.dial, ps, sampler, homeFx);
        else if (turn.set != DialSet::None) grid.stationDialToBase(turn.dial, ps, sampler, homeFx);
        else if (DeliberateClear::isLoopPad(aimed)) grid.undoPad(aimed.d1, ps, link, audio);
        else if (aimed.d1 == kApcTapTempoNote) grid.tempoToBase(link);
        else if (aimed.d1 == kApcBtnStopAllNote || aimed.d1 == kApcStopOrPlayNote) {
            edges.letGo(source, dispatch);
            grid.hushSynth();
            grid.letSynthMovesGo();
        } else grid.bankToBase(aimed.d1, ps, sampler, homeFx);
        fullRefreshOwed = true;
    };
    auto takeOne = [&](OwnSequencerGuard& guard, ControllerSurface& logic, LoneTap& shiftTap, const char* taughtAs, int source, const MidiMsg& received, int64_t atMicros) {
        logic.hears(received);
        lastPlayedOn = &logic.profile();
        guard.take(received, atMicros, [&] { grid.abandonGestures(nowMs()); }, [&](const MidiMsg& raw, int64_t pressedAt) {
            currentPressMicros() = pressedAt;
            MidiMsg mapped[ControllerSurface::kMaxOut];
            const bool byTheMap = logic.profile().followsTheMap;
            grid.followTheMap(byTheMap);
            struct OffTheMapAgain { ApcGrid& grid; ~OffTheMapAgain() { grid.followTheMap(false); } } offTheMapAgain{ grid };
            const bool fromFunctions = byTheMap && raw.channel == kRawFunctionsChannel && raw.type == kControlChange;
            const int count = portal.mapInput(source, taughtAs, raw, mapped, [&] {
                if (fromFunctions && within(raw.d1, kMapFaderLowBitsFirstCc, kMapFaders)) {
                    logic.faderLowBits(raw.d1 - kMapFaderLowBitsFirstCc) = raw.d2;
                    return 0;
                }
                if (!byTheMap) return logic.map(raw, mapped);
                const MapRoute route = routeOnTheMap(raw, mapped[0]);
                return route == MapRoute::AsPlayed ? logic.map(raw, mapped) : route == MapRoute::Mapped ? 1 : 0;
            });
            grid.nextMoveIsFinerBy(raw.type == kPitchBend ? raw.d1 : fromFunctions && within(raw.d1, kMapFaderFirstCc, kMapFaders) ? logic.faderLowBits(raw.d1 - kMapFaderFirstCc) : 0);
            for (int k = 0; k < count; k++) {
                if (isNoteType(mapped[k].type) && mapped[k].channel == kApcPadChannel && mapped[k].d1 == kApcKeyboardPatternNote) {
                    if (messagePressed(mapped[k]) && bleConfig.clockToKeyboard) guard.toggleKeyboardPattern();
                    continue;
                }
                if (mapped[k].type == kControlChange && mapped[k].d1 == kApcAbsolutePitchCc) edges.bent(source, mapped[k].d2 != InputEdges::kApcPitchCentre);
                if (logic.mayLoseReleases() && deliberateClear.aimsAt(source, mapped[k])) {
                    bringToBase(source, mapped[k]);
                    continue;
                }
                if (logic.mayLoseReleases() && deliberateClear.swallows(source, mapped[k], grid.shiftHeld(), pressedAt)) {
                    if (deliberateClear.waits()) grid.beginBackToBase();
                    if (deliberateClear.takeTap()) dispatch(MidiMsg{ kNoteOn, kApcPadChannel, (uint8_t)kApcUndoNote, 127 });
                    continue;
                }
                grid.keysSoundAtOnce(&logic.profile() != &midiInterfaceProfile());
                deliver(source, mapped[k], InputEdges::laneOf(raw));
                grid.keysSoundAtOnce(false);
                if (!logic.profile().hasItsOwnSynthMode || !isNoteType(mapped[k].type) || raw.channel != kSmkDeePadsChannel) continue;
                const bool isShift = mapped[k].d1 == kApcBtnShift;
                if (messagePressed(mapped[k])) shiftTap.pressed(isShift, pressedAt);
                else if (shiftTap.released(isShift, pressedAt)) {
                    logic.turnPage();
                    fullRefreshOwed = true;
                }
            }
        });
        currentPressMicros() = atMicros;
    };
    auto takeGuarded = [&](OwnSequencerGuard& guard, ControllerSurface& logic, LoneTap& shiftTap, const char* taughtAs, int source, const MidiMsg& received, int64_t atMicros) {
        const auto take = [&](const MidiMsg& m) { takeOne(guard, logic, shiftTap, taughtAs, source, m, atMicros); };
        if (ControllerSurface::letsEverythingGo(received)) {
            if (logic.mayLoseReleases()) {
                deliberateClear.forget(source);
                if (edges.holdsAnything(source)) grid.abandonGestures(nowMs());
                pressesInFlight().note(sourceRecord(frameNow(), FlightKind::AllLetGo, source));
                edges.letGo(source, dispatch);
                noteHandled(FlightKind::AllLetGo, currentPressMicros());
                shiftTap.forget();
            } else if (!logic.profile().playsItsOwnSequence) {
                if (logic.holdsAnythingOn(received.channel)) grid.abandonGestures(nowMs());
                logic.releasesOwedTo(received, take);
            }
        }
        take(received);
    };
    auto releaseSource = [&](int source) {
        currentPressMicros() = monotonicRawMicros();
        pressesInFlight().note(sourceRecord(frameNow(), FlightKind::SourceCloses, source));
        deliberateClear.forget(source);
        if (edges.holdsAnything(source)) grid.abandonGestures(nowMs());
        edges.close(source, dispatch);
        noteHandled(FlightKind::SourceCloses, currentPressMicros());
    };
    auto asInjected = [&](auto&& deliverThem) {
        const uint64_t before = g_midiEvents.load(std::memory_order_relaxed);
        withoutHands(deliverThem);
        g_midiInjected.fetch_add(g_midiEvents.load(std::memory_order_relaxed) - before, std::memory_order_release);
    };
    auto releaseClosedSources = [&]() {
        for (int source : closedSources) releaseSource(source);
        closedSources.clear();
    };
    auto alsoOnUsb = [&](const ControllerProfile* profile) {
        return std::any_of(surfaces.begin(), surfaces.end(), [&](const auto& s) { return s->in && s->profile == profile; });
    };

    int levelSlots[KeyboardView::kLoops];
    for (int loop = 0; loop < KeyboardView::kLoops; loop++) levelSlots[loop] = ps.getSlot("looper" + std::to_string(loop) + "/vol");
    auto rawmidiQueued = [](snd_rawmidi_t* out) -> size_t {
        snd_rawmidi_params_t* params;
        snd_rawmidi_params_alloca(&params);
        snd_rawmidi_status_t* st;
        snd_rawmidi_status_alloca(&st);
        if (snd_rawmidi_params_current(out, params) < 0 || snd_rawmidi_status(out, st) < 0) return SIZE_MAX;
        const size_t size = snd_rawmidi_params_get_buffer_size(params), free = snd_rawmidi_status_get_avail(st);
        return size > free ? size - free : 0;
    };
    auto rawmidiRoom = [](snd_rawmidi_t* out) -> size_t {
        snd_rawmidi_status_t* st;
        snd_rawmidi_status_alloca(&st);
        return snd_rawmidi_status(out, st) < 0 ? 0 : snd_rawmidi_status_get_avail(st);
    };
    auto wearLinkLayout = [&](auto& surface) {
        fprintf(stderr, "[midi] a keyboard with the MC-420 link: its own layout replaces %s\n", surface.profile->name);
        releaseSource(surface.source);
        surface.source = edges.open();
        noteOpened(surface.source, FlightDoor::Cable, kNoKeys, true);
        grid.firstMovesAreOnlyPlaces(surface.source);
        grid.momentKeysOf(surface.source, kNoKeys);
        surface.profile = &linkedKeyboardProfile();
        surface.logic = std::make_unique<ControllerSurface>(*surface.profile);
        surface.guard = std::make_unique<OwnSequencerGuard>(*surface.profile);
    };
    auto takeLinkMessage = [&](auto& surface, const uint8_t* midi, size_t n) {
        if (KeyboardLink::isHello(midi, n) && !surface.profile->followsTheMap) wearLinkLayout(surface);
        KeyboardLink& link = surface.linkToKeyboard;
        const bool wasOpen = link.open();
        if (!link.receive(midi, n, monotonicMicros(), freshSession())) return;
        const auto tellPlaces = [&] { if (const uint8_t* places = link.newFaderPlaces()) grid.faderPlacesAre(surface.source, places); };
        tellPlaces();
        if (wasOpen) return;
        fprintf(stderr, "[midi] the keyboard and the MC-420 are linked\n");
        grid.firstMovesAreOnlyPlaces(surface.source);
        tellPlaces();
    };
    int64_t linkedKeyboardsWakeAt = INT64_MAX;
    const auto loopOutlinesOnHeap = std::make_unique<LoopOutlines<KeyboardView::kLoops>>();
    LoopOutlines<KeyboardView::kLoops>& loopOutlines = *loopOutlinesOnHeap;
    const auto sharedFramesOnHeap = std::make_unique<PortalHook>();
    PortalHook& sharedFrames = *sharedFramesOnHeap;
    LinkBridge* const session = link;
    auto serveLinkedKeyboards = [&](bool mayHaveChanged) {
        const int64_t at = monotonicMicros();
        if (!mayHaveChanged && at < linkedKeyboardsWakeAt) return;
        linkedKeyboardsWakeAt = INT64_MAX;
        std::unique_ptr<KeyboardView> view;
        double partnerBpm = 0.0, newPartnerBpm = 0.0;
        bool partnerPlays = false;
        auto serve = [&](auto& surface, size_t room, int64_t roomReturns, auto&& send) {
            KeyboardLink& link = surface.linkToKeyboard;
            if (!link.open()) return;
            if (link.wentSilent(at)) {
                link.end();
                deliberateClear.forget(surface.source);
                if (edges.holdsAnything(surface.source)) grid.abandonGestures(nowMs());
                edges.letGo(surface.source, dispatch);
                return;
            }
            partnerPlays = partnerPlays || link.partnerPlays();
            if (link.partnerPlays()) partnerBpm = link.partnerBpm();
            if (const double said = link.takeNewTempo(); said > 0.0) newPartnerBpm = said;
            bool sentSomething = false;
            const bool allSent = link.answered(room, [&](const uint8_t* midi, size_t n) {
                sentSomething = true;
                send(midi, n);
            });
            if (link.wantsTheBeat()) {
                const ClockTimeline line = clockTimelineOf(session);
                if (line.valid && allSent && !sentSomething && at >= link.beatDueAt() && room >= KeyboardLink::kBeatFrame) {
                    const int64_t sending = monotonicMicros();
                    link.sendBeat(line.pulseAt(sending) / kClockPulsesPerBeat, line.bpm, sending, send);
                    sentSomething = true;
                }
                linkedKeyboardsWakeAt = std::min(linkedKeyboardsWakeAt, std::max(link.beatDueAt(), at + roomReturns));
            }
            const bool screenMaySend = allSent && !sentSomething && room >= KeyboardScreen::kLargestFrame;
            const int64_t idleUntil = at + (allSent && screenMaySend ? KeyboardLink::kSilenceEndsMicros / 3 : roomReturns);
            linkedKeyboardsWakeAt = std::min(linkedKeyboardsWakeAt, idleUntil);
            if (!screenMaySend) return;
            if (!link.screenDue(at)) {
                linkedKeyboardsWakeAt = std::min(linkedKeyboardsWakeAt, link.screenDueAt());
                return;
            }
            if (!view) {
                sharedFrames.readFrom(audio, session, activeSampleRate());
                view = std::make_unique<KeyboardView>(screenView(grid, ps, audio, sharedFrames.frame(), telemetryOf(audio), deliberateClear, levelSlots, loopOutlines));
                const ClockTimeline toldByBeat = clockTimelineOf(session);
                view->beatKnown = toldByBeat.valid;
                view->beat = toldByBeat.valid ? toldByBeat.pulseAt(sharedFrames.frame().nowUs) / kClockPulsesPerBeat : 0.0;
            }
            linkedKeyboardsWakeAt = std::min(linkedKeyboardsWakeAt, link.sendScreen(*view, at, roomReturns, send));
        };
        for (auto& s : surfaces) {
            if (!s->in || !s->out || !s->linkToKeyboard.open()) continue;
            const size_t queued = rawmidiQueued(s->out);
            serve(*s, queued < kKeyboardMostQueued ? kKeyboardMostQueued - queued : 0, kKeyboardUsbRoomReturnsMicros, [&](const uint8_t* midi, size_t n) { sendTo(s->out, midi, n); });
        }
        for (int i = 0; i < kMaxBleLinks; i++) {
            BleSurface& b = bleSurfaces[(size_t)i];
            if (!b.logic || !b.linkToKeyboard.open()) continue;
            serve(b, ble.waitingToSend(i) ? 0 : kKeyboardRadioRoom, ble.linkIntervalUs(i), [&](const uint8_t* midi, size_t n) { ble.sendInTurn(i, midi, n, monotonicRawMicros()); });
        }
        followPartnerTempo(grid, session, newPartnerBpm, partnerBpm, partnerPlays);
    };
    int64_t keyboardClocksWakeAt = INT64_MAX;
    auto serveKeyboardClocks = [&]() {
        keyboardClocksWakeAt = INT64_MAX;
        if (!bleConfig.clockToKeyboard) return;
        const int64_t at = monotonicMicros();
        auto serve = [&](KeyboardClock& clock, const OwnSequencerGuard& guard, int64_t leadMicros, auto&& send) {
            if (at >= clock.nextWakeMicros()) clock.serve(at, clockTimelineOf(link), leadMicros, guard.twoModes().patternWanted(), guard.twoModes().stoppedByItself(), send);
            keyboardClocksWakeAt = std::min(keyboardClocksWakeAt, clock.nextWakeMicros());
        };
        for (auto& s : surfaces) {
            if (!s->in || !s->out || !s->profile->hasItsOwnSynthMode) continue;
            serve(s->clock, *s->guard, 0, [&](const uint8_t* midi, size_t n, int64_t) { if (rawmidiRoom(s->out) >= n) sendTo(s->out, midi, n); });
        }
        for (int i = 0; i < kMaxBleLinks; i++) {
            BleSurface& b = bleSurfaces[(size_t)i];
            if (!b.logic || !b.profile->hasItsOwnSynthMode) continue;
            serve(b.clock, *b.guard, ble.linkIntervalUs(i) / 2, [&](const uint8_t* midi, size_t n, int64_t lateMicros) { ble.sendAtOnce(i, midi, n, monotonicRawMicros(), lateMicros); });
        }
    };
    auto bleSink = makeBleSink(
        [&](int link, const char* name) {
            BleSurface& b = bleSurfaces[(size_t)link];
            b.profile = &bleProfileFor(name);
            b.fromTheLab = ble.isLabLink(link);
            b.taughtAs = bleTaughtName(*b.profile, name);
            b.logic = std::make_unique<ControllerSurface>(*b.profile);
            b.guard = std::make_unique<OwnSequencerGuard>(*b.profile);
            b.clock = KeyboardClock();
            resumeModes(*b.profile, *b.guard);
            b.guard->finishesRecordings([&finishesARecording, logic = b.logic.get()](const MidiMsg& pad) { return finishesARecording(*logic, pad); });
            b.logic->resumePage(lastPageOf[b.profile]);
            b.source = edges.open();
            grid.firstMovesAreOnlyPlaces(b.source);
            grid.momentKeysOf(b.source, momentKeysOn(*b.profile));
            noteOpened(b.source, FlightDoor::Radio, momentKeysOn(*b.profile), true);
            fprintf(stderr, "[midi] reading Bluetooth \"%s\" (%s profile%s, %s)\n", name, b.profile->name,
                    b.profile->witnessed ? "" : ", unwitnessed table", b.profile->layout);
        },
        [&](int link, const uint8_t* bytes, uint8_t size, int64_t pressUs) {
            BleSurface& b = bleSurfaces[(size_t)link];
            if (!b.logic) return;
            auto take = [&] {
                grid.pressesComeByRadio(true);
                struct ByWireAgain { ApcGrid& grid; ~ByWireAgain() { grid.pressesComeByRadio(false); } } byWireAgain{ grid };
                if (bytes[0] == 0xF0) {
                    if (KeyboardLink::isOurs(bytes, size)) {
                        takeLinkMessage(b, bytes, size);
                        linkedKeyboardsWakeAt = 0;
                    }
                    return;
                }
                if (isTempoByte(bytes[0])) { b.guard->tempoByte(bytes[0], pressUs); return; }
                const MidiMsg raw{ (uint8_t)(bytes[0] & 0xF0), (uint8_t)(bytes[0] & 0x0F), size > 1 ? bytes[1] : (uint8_t)0, size > 2 ? bytes[2] : (uint8_t)0 };
                const bool letsGo = isNoteType(raw.type) ? !messagePressed(raw) : raw.type == kControlChange && raw.d1 == kSustainCc && raw.d2 == 0;
                if (!letsGo && !ControllerSurface::letsEverythingGo(raw) && alsoOnUsb(b.profile)) {
                    MidiMsg playedByUsb[ControllerSurface::kMaxOut];
                    if (b.guard->wouldTake(raw, pressUs) && raw.type == kControlChange) b.logic->map(raw, playedByUsb);
                    return;
                }
                takeGuarded(*b.guard, *b.logic, b.shiftTap, b.taughtAs.c_str(), b.source, raw, pressUs);
            };
            if (b.fromTheLab) asInjected(take);
            else take();
        },
        [&](int link) {
            BleSurface& b = bleSurfaces[(size_t)link];
            if (b.logic) lastPageOf[b.profile] = b.logic->page();
            if (b.logic) modesAcrossLinks.leave(*b.profile, *b.guard, monotonicRawMicros());
            if (b.source != InputEdges::kNoSource) {
                if (b.fromTheLab) asInjected([&] { releaseSource(b.source); });
                else releaseSource(b.source);
            }
            b = BleSurface{};
        });
    const auto openForPlayersWithoutACable = [&] {
        const int source = edges.open();
        grid.forgetFaderPlaces(source);
        grid.momentKeysOf(source, ApcGrid::kFirstDrumKey);
        noteOpened(source, FlightDoor::NoCable, ApcGrid::kFirstDrumKey, false);
        return source;
    };
    int remoteSource = openForPlayersWithoutACable();
    HoldsOfASilentSender remoteHolds;
    int portalSource = openForPlayersWithoutACable();
    auto servePortal = [&]() {
        portal.drain([&](const PortalControl& c) {
            currentPressMicros() = monotonicRawMicros();
            if (c.kind == PortalControl::Kind::ReleaseAll) {
                releaseSource(portalSource);
                portalSource = openForPlayersWithoutACable();
            } else if (c.kind == PortalControl::Kind::Dial) {
                pressesInFlight().note(dialRecord(frameNow(), c.bytes[0], c.dial));
                grid.setDial(c.bytes[0], (float)c.dial / 65535.0f, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr);
                noteHandled(FlightKind::PortalSays, currentPressMicros());
                showHandTurn(c.bytes[0]);
                fullRefreshOwed = true;
            } else {
                withoutHands([&] { deliver(portalSource, MidiMsg{ (uint8_t)(c.bytes[0] & 0xF0), (uint8_t)(c.bytes[0] & 0x0F), c.bytes[1], c.bytes[2] }); });
            }
        });
        if (!portal.watched()) return;
        for (int d = 0; d < kPortalDials; d++) portal.publishDial(d, grid.dialValue(d, ps, audio ? audio->sampler() : nullptr, audio ? audio->homeFx() : nullptr));
        uint8_t controllers = (uint8_t)surfaces.size();
        for (const BleSurface& b : bleSurfaces) if (b.logic) controllers++;
        publishShownSurface();
        publishShownHold();
        portal.publishMoves(grid.dialsWithAMove());
        portal.publishSynthSound(grid.synthSoundIndex());
        portal.publishPage((PortalDialPage)grid.dialPage(), (grid.shiftHeld() ? kPortalShiftHeld : 0u) | (grid.undoAvailable() ? kPortalUndoAvailable : 0u), controllers);
    };
    auto serveBleRequests = [&]() {
        bleRequests().take([&] { ble.requestPairing(monotonicRawMicros()); },
                           [&] { ble.cancelPairing(); },
                           [&](uint32_t passkey) { ble.enterPasskey(passkey, monotonicRawMicros()); },
                           [&](const BleKeyboard& k) {
                               BleAddress a;
                               memcpy(a.b, k.address, sizeof a.b);
                               a.type = k.addressType;
                               ble.forget(a, monotonicRawMicros(), bleSink);
                               publishBleStatus(ble.status());
                           },
                           [&](const BleKeyboard& k) {
                               BleAddress a;
                               memcpy(a.b, k.address, sizeof a.b);
                               a.type = k.addressType;
                               ble.pairWithNearby(a, monotonicRawMicros());
                           });
    };
    portal.attach();
    int injectSource = InputEdges::kNoSource;
    auto flushLeds = [&](unsigned n) {
        for (auto& s : surfaces) {
            if (!s->out) continue;
            const LedProto proto = s->profile->led.proto;
            if (proto == LedProto::None) continue;
            const bool drawnOnlyFromShadow = proto == LedProto::ApcRaw;
            if (drawnOnlyFromShadow && s->settledLedGeneration == ledShadowGeneration) continue;
            LedBatch batch(s->out);
            s->logic->flush(ledShadow, ledShadowValid, n, [&](const uint8_t* b, size_t len) { return batch.add(b, len); });
            const bool complete = batch.finish();
            if (batch.writeFailed()) s->logic->invalidate();
            s->settledLedGeneration = complete ? ledShadowGeneration : 0;
        }
        for (int i = 0; i < kMaxBleLinks; i++) {
            BleSurface& b = bleSurfaces[(size_t)i];
            if (!b.logic || b.profile->led.proto == LedProto::None || ble.waitingToSend(i)) continue;
            size_t room = kKeyboardRadioRoom;
            const auto send = [&](const uint8_t* bytes, size_t len) {
                if (len > room) return false;
                ble.sendInTurn(i, bytes, len, monotonicRawMicros());
                room -= len;
                return true;
            };
            if (!b.lightsAreOurs && b.profile->initLen && !send(b.profile->init, b.profile->initLen)) continue;
            b.lightsAreOurs = true;
            b.logic->flush(ledShadow, ledShadowValid, n, send);
        }
    };
    auto darkenControllers = [&]() {
        bool any = false;
        for (auto& s : surfaces) if (s->in && s->out && s->profile->led.proto != LedProto::None) { s->logic->goesDark(); any = true; }
        for (BleSurface& b : bleSurfaces) if (b.logic && b.profile->led.proto != LedProto::None) { b.logic->goesDark(); any = true; }
        for (const int64_t until = monotonicRawMicros() + kKeyboardGoodbyeMicros; any && monotonicRawMicros() < until;) {
            flushLeds(nowMs());
            ble.finishSending(monotonicRawMicros());
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        for (auto& s : surfaces) if (s->in && s->out && s->profile->exitLen) sendTo(s->out, s->profile->exit, s->profile->exitLen);
        for (int i = 0; i < kMaxBleLinks; i++) {
            const BleSurface& b = bleSurfaces[(size_t)i];
            if (b.logic && b.lightsAreOurs && b.profile->exitLen) ble.sendInTurn(i, b.profile->exit, b.profile->exitLen, monotonicRawMicros());
        }
    };
    uint32_t windowInputMaxUs = 0, windowLedMaxUs = 0;
    unsigned windowStartMs = nowMs();

    bool warnedNoDevice = false;
    constexpr int kPollTimeoutMs = 100;
    constexpr int kBeatPadWakeMaxMs = 33;
    constexpr unsigned kRescanMs = 2000;
    constexpr unsigned kLivenessProbeMs = 1000;
    constexpr unsigned kHousekeepingMs = 10;
    constexpr unsigned kHotplugSettleMs = 100;
    constexpr unsigned kHotplugFollowMs = 500;
    constexpr unsigned kHotplugWindowMs = 3000;
    constexpr unsigned kRescanBackstopMs = 10000;
    constexpr unsigned kLatencyTrimPollMs = 250;
    unsigned lastHousekeepingMs = nowMs() - kHousekeepingMs;
    bool housekeepingOwed = false;
    MidiParser injectParser;
    LabKeyboardDoor labKeyboard;
    MidiParser remoteParser;
    std::vector<uint8_t> remoteBytes;
    remoteBytes.reserve(RemoteMidiQueue::kCapacity);
    ControlFileWatch fileWatch;
    unsigned nextScanMs = nowMs();
    unsigned hotplugWindowEndMs = nowMs();
    unsigned lastLivenessProbeMs = nowMs();
    unsigned nextLatencyTrimMs = nowMs() + kLatencyTrimPollMs;
    AudioThread::setLatencyTrim(readRuntimeLatencyTrim());
    int64_t lastFlashNextMicros = -1;
    std::vector<struct pollfd> pfds;
    size_t basePollCount = 0;
    size_t listenSlot = 0, connSlot = 0, newcomerSlot = 0, remoteSlot = 0, watchSlot = 0, sequencerSlot = 0;
    const int sequencerWakeFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (audio && audio->sequencer() && sequencerWakeFd >= 0) audio->sequencer()->attachFollowerWake(sequencerWakeFd);
    bool anySoftwareLedSurface = false;
    auto rebuildPollSet = [&]() {
        size_t total = 6;
        anySoftwareLedSurface = false;
        for (auto& s : surfaces) {
            total += (size_t)s->nfds;
            const LedProto proto = s->profile->led.proto;
            if (s->out && proto != LedProto::None && proto != LedProto::ApcRaw) anySoftwareLedSurface = true;
        }
        pfds.assign(total, pollfd{-1, 0, 0});
        size_t at = 0;
        for (auto& s : surfaces) {
            if (s->nfds > 0) snd_rawmidi_poll_descriptors(s->in, &pfds[at], (unsigned)s->nfds);
            at += (size_t)s->nfds;
        }
        listenSlot = at;
        connSlot = at + 1;
        remoteSlot = at + 2;
        watchSlot = at + 3;
        sequencerSlot = at + 4;
        newcomerSlot = at + 5;
        pfds[listenSlot] = pollfd{injected.listener(), POLLIN, 0};
        pfds[remoteSlot] = pollfd{remoteMidiQueue().wakeFd(), POLLIN, 0};
        pfds[watchSlot] = pollfd{fileWatch.fd(), POLLIN, 0};
        pfds[sequencerSlot] = pollfd{sequencerWakeFd, POLLIN, 0};
        basePollCount = pfds.size();
        pollSetStale = false;
    };
    auto shadowBlinks = [&]() {
        for (int n = 0; n < 128; n++) if (ledShadowValid[n] && apcLedState(ledShadow[n]).blink) return true;
        return false;
    };
    auto soundScanIntervalMs = [&](unsigned n) -> unsigned {
        if (!fileWatch.soundDevicesWatched()) return kRescanMs;
        return msUntil(hotplugWindowEndMs, n) > 0 ? kHotplugFollowMs : kRescanBackstopMs;
    };
    auto probeLiveness = [&](unsigned n) {
        lastLivenessProbeMs = n;
        for (auto& s : surfaces) {
            if (!s->in || !s->statPath[0] || s->probeFd < 0) continue;
            struct stat fdStat{}, pathStat{};
            const bool stillThere = fstat(s->probeFd, &fdStat) == 0
                && stat(s->statPath, &pathStat) == 0
                && fdStat.st_ino == pathStat.st_ino
                && fdStat.st_dev == pathStat.st_dev;
            if (!stillThere) closeSurface(*s, "disconnected -- will keep rescanning until a controller reappears");
        }
    };
    while (run.load()) {
        if (audio) {
            grid.followPattern(audio->sequencer(), ps, audio->sampler(), audio->homeFx());
        }
        {
            const unsigned n = nowMs();
            if (msUntil(nextScanMs, n) == 0) {
                if (fileWatch.soundDevicesWatched()) probeLiveness(n);
                scan();
                grid.followInputRoutes(ps);
                nextScanMs = n + soundScanIntervalMs(n);
            }
        }
        if (surfaces.empty() && !warnedNoDevice) {
            fprintf(stderr, "[midi] no MIDI input found (probed hw:0..7) -- params hold, will keep rescanning until one appears\n");
            warnedNoDevice = true;
        }
        if (!surfaces.empty()) warnedNoDevice = false;
        if (pollSetStale) rebuildPollSet();

        const unsigned waitFromMs = nowMs();
        int64_t waitUs = (surfaces.empty() ? (int64_t)kRescanMs : (int64_t)kPollTimeoutMs) * 1000;
        auto wakeWithinMs = [&](unsigned ms) { waitUs = std::min<int64_t>(waitUs, (int64_t)ms * 1000); };
        wakeWithinMs(msUntil(nextScanMs, waitFromMs));
        if (!fileWatch.soundDevicesWatched()) wakeWithinMs(msUntil(lastLivenessProbeMs + kLivenessProbeMs, waitFromMs));
        if (!fileWatch.runtimeDirWatched()) wakeWithinMs(msUntil(nextLatencyTrimMs, waitFromMs));
        wakeWithinMs(grid.msUntilNextDeadline(waitFromMs));
        wakeWithinMs(leds.msUntilClipFlashEnds(waitFromMs));
        if (fullRefreshOwed) wakeWithinMs(leds.msUntilNextRefresh(waitFromMs));
        int64_t flashAtUs = INT64_MAX;
        const BeatPadClock waitClock = beatPadClockFrom(link);
        wakeWithinMs(leds.msUntilParametersPadTurns(waitFromMs, grid, waitClock));
        if (waitClock.live) {
            const int64_t untilUs = std::max<int64_t>(0, beatPadNextChangeMicros(waitClock) - waitClock.nowMicros);
            flashAtUs = monotonicMicros() + untilUs;
            waitUs = std::min<int64_t>(waitUs, untilUs);
            if (grid.changesWithoutInput()) wakeWithinMs(kBeatPadWakeMaxMs);
        }
        if (anySoftwareLedSurface && shadowBlinks()) wakeWithinMs(kSoftBlinkHalfPeriodMs - waitFromMs % kSoftBlinkHalfPeriodMs);
        if (leds.saveLightMoves()) wakeWithinMs(kBeatPadWakeMaxMs);
        wakeWithinMs(radio.msUntilNextStage(waitFromMs));
        wakeWithinMs(radio.msUntilLightChange(waitFromMs));
        if (portal.approval() == PortalApproval::Pending) wakeWithinMs(kSoftBlinkHalfPeriodMs);
        if (edges.wouldChangeAnythingByLettingGo(remoteSource)) wakeWithinMs(remoteHolds.msUntilTheyEnd(waitFromMs));
        {
            const int64_t bleDueUs = ble.nextWakeUs();
            if (bleDueUs != INT64_MAX) waitUs = std::min<int64_t>(waitUs, std::max<int64_t>(0, bleDueUs - monotonicRawMicros()));
        }

        if (deliberateClear.waits()) waitUs = std::min<int64_t>(waitUs, std::max<int64_t>(0, deliberateClear.dueMicros() - monotonicRawMicros()));
        if (keyboardClocksWakeAt != INT64_MAX) waitUs = std::min<int64_t>(waitUs, std::max<int64_t>(0, keyboardClocksWakeAt - monotonicMicros()));

        if (linkedKeyboardsWakeAt != INT64_MAX) waitUs = std::min<int64_t>(waitUs, std::max<int64_t>(0, linkedKeyboardsWakeAt - monotonicMicros()));

        if (housekeepingOwed) {
            const unsigned since = nowMs() - lastHousekeepingMs;
            const int owedMs = since < kHousekeepingMs ? (int)(kHousekeepingMs - since) : 1;
            waitUs = std::min<int64_t>(waitUs, (int64_t)owedMs * 1000);
        }

        pfds.resize(basePollCount);
        ble.appendPollFds(pfds);
        const size_t bleSlots = pfds.size() - basePollCount;
        labKeyboard.appendPollFds(pfds);
        pfds[connSlot] = pollfd{injected.client(), POLLIN, 0};
        pfds[newcomerSlot] = pollfd{injected.newcomer(), POLLIN, 0};
        const timespec wait{ (time_t)(waitUs / 1000000), (long)(waitUs % 1000000) * 1000 };
        const int pr = ppoll(pfds.data(), (nfds_t)pfds.size(), &wait, nullptr);
        const int64_t serviceStartUs = monotonicMicros();
        const bool wokenForKeyboardClock = serviceStartUs >= keyboardClocksWakeAt || serviceStartUs >= linkedKeyboardsWakeAt;
        if (wokenForKeyboardClock) serveKeyboardClocks();
        const bool housekeeping = (pr <= 0 && !wokenForKeyboardClock) || serviceStartUs >= flashAtUs || nowMs() - lastHousekeepingMs >= kHousekeepingMs;
        {
            const unsigned n = nowMs();
            if (grid.msUntilNextDeadline(n) == 0 || leds.msUntilClipFlashEnds(n) == 0) fullRefreshOwed = true;
        }
        if (pr > 0 && housekeeping) {
            letHoldsRunOut(nowMs(), telemetryOf(audio));
        }
        if (pr > 0 && (pfds[watchSlot].revents & POLLIN)) {
            const ControlFileChanges changed = fileWatch.drain();
            const unsigned n = nowMs();
            if (changed.soundDevices) {
                hotplugWindowEndMs = n + kHotplugWindowMs;
                if (msUntil(nextScanMs, n) > kHotplugSettleMs) nextScanMs = n + kHotplugSettleMs;
                probeLiveness(n);
            }
            if (changed.latencyTrim) AudioThread::setLatencyTrim(readRuntimeLatencyTrim());
        }
        if (!fileWatch.runtimeDirWatched()) {
            const unsigned n = nowMs();
            if (msUntil(nextLatencyTrimMs, n) == 0) {
                nextLatencyTrimMs = n + kLatencyTrimPollMs;
                AudioThread::setLatencyTrim(readRuntimeLatencyTrim());
            }
        }
        if (pr > 0) {
            injected.service(pfds[listenSlot].revents, pfds[connSlot].revents, pfds[newcomerSlot].revents, [] { return remoteToken().current(); },
                [&] {
                    injectParser = MidiParser{};
                    injectSource = openForPlayersWithoutACable();
                },
                [&] {
                    asInjected([&] { releaseSource(injectSource); });
                    injectSource = InputEdges::kNoSource;
                },
                [&](const uint8_t* bytes, size_t n) {
                    currentPressMicros() = monotonicRawMicros();
                    for (size_t i = 0; i < n; i++) {
                        MidiMsg m;
                        if (injectParser.feed(bytes[i], m)) asInjected([&] { deliver(injectSource, m); });
                    }
                });
        }
        if (pr > 0 && (pfds[remoteSlot].revents & POLLIN)) remoteMidiQueue().clearWake();
        if (pr > 0 && (pfds[sequencerSlot].revents & POLLIN)) {
            uint64_t wakes = 0;
            const ssize_t got = read(sequencerWakeFd, &wakes, sizeof wakes);
            (void)got;
        }
        ble.service(pfds.data() + basePollCount, bleSlots, monotonicRawMicros(), bleSink);
        labKeyboard.service(monotonicRawMicros(), remoteToken().current(), [&](int fd, const LabKeyboardOffer& offer) {
            ble.adoptLabLink(fd, offer.name.c_str(), (uint16_t)offer.intervalUnits, (uint16_t)offer.mtu, monotonicRawMicros(), bleSink);
        });
        serveBleRequests();
        servePortal();
        serviceRadio(nowMs());
        remoteMidiQueue().drainInto(remoteBytes);
        if (!remoteBytes.empty()) {
            currentPressMicros() = monotonicRawMicros();
            remoteHolds.heard(nowMs());
        } else if (edges.wouldChangeAnythingByLettingGo(remoteSource) && remoteHolds.msUntilTheyEnd(nowMs()) == 0) {
            fprintf(stderr, "[midi] udp/4446 sent nothing for %u ms while it held something: what it held is let go\n", HoldsOfASilentSender::kLetsGoAfterMs);
            asInjected([&] { releaseSource(remoteSource); });
            remoteSource = openForPlayersWithoutACable();
            remoteParser = MidiParser{};
        }
        for (uint8_t remoteByte : remoteBytes) {
            MidiMsg m;
            if (remoteParser.feed(remoteByte, m)) asInjected([&] { deliver(remoteSource, m); });
        }

        size_t at = 0;
        for (auto& s : surfaces) {
            bool ready = false;
            for (int i = 0; i < s->nfds; i++) if (pfds[at + (size_t)i].revents & (POLLIN | POLLERR | POLLHUP)) ready = true;
            at += (size_t)s->nfds;
            if (!ready || !s->in) continue;
            uint8_t buf[64];
            for (;;) {
                ssize_t got = readWithStamp(s->in, s->stamped, buf, sizeof buf);
                if (got == -EAGAIN || got == 0) break;
                if (got < 0) { closeSurface(*s, "read failed -- disconnected, will keep rescanning"); break; }
                for (ssize_t i = 0; i < got; i++) {
                    if (isTempoByte(buf[i])) { s->guard->tempoByte(buf[i], currentPressMicros()); continue; }
                    MidiMsg raw;
                    const bool complete = s->parser.feed(buf[i], raw);
                    const uint8_t* sx = nullptr;
                    size_t sxLen = 0;
                    const bool sysexEnds = s->parser.takeSysex(sx, sxLen);
                    if (sysexEnds && KeyboardLink::isOurs(sx, sxLen)) {
                        takeLinkMessage(*s, sx, sxLen);
                        linkedKeyboardsWakeAt = 0;
                    }
                    if (sysexEnds && s->profile->sysexReply && s->out) {
                        uint8_t reply[512];
                        const size_t n = s->profile->sysexReply(sx, sxLen, reply, sizeof reply);
                        if (n) {
                            sendTo(s->out, reply, n);
                            fprintf(stderr, "[midi] %s (%s) answered a %zu-byte SysEx with %zu bytes\n", s->dev, s->profile->name, sxLen, n);
                        }
                    }
                    if (!complete) continue;
                    takeGuarded(*s->guard, *s->logic, s->shiftTap, s->profile->name, s->source, raw, currentPressMicros());
                }
                if (!s->stamped && got < (ssize_t)sizeof buf) break;
            }
        }

        if (!fileWatch.soundDevicesWatched()) {
            const unsigned n = nowMs();
            if (n - lastLivenessProbeMs >= kLivenessProbeMs) probeLiveness(n);
        }
        if (pr > 0) {
            const uint32_t us = (uint32_t)(monotonicMicros() - serviceStartUs);
            if (us > windowInputMaxUs) windowInputMaxUs = us;
        }

        const BeatPadClock clock = beatPadClockFrom(link);
        if (clock.live) {
            const int64_t leadMicros = static_cast<int64_t>(kBeatLeadMs) * 1000;
            const int64_t nextBeatMicros = clock.beatStartMicros + clock.beatLenMicros;
            const bool leadOpen = nextBeatMicros - clock.nowMicros <= leadMicros;
            const int colourBeat = leadOpen ? (clock.beatIndex + 1) % static_cast<int>(kLinkQuantum) : clock.beatIndex;
            if (leadOpen && nextBeatMicros != lastFlashNextMicros) {
                lastFlashNextMicros = nextBeatMicros;
                const int64_t flashStartMicros = nextBeatMicros - leadMicros;
                const MetronomeState state = metronomeStateFor(colourBeat);
                publishBeatPadMark(colourBeat, clock.nowMicros - flashStartMicros, clock.bpm, state.flash, state.background);
            }
        }

        releaseClosedSources();
        if (eraseClosedSurfaces()) { publishSurfaceCard(); nextScanMs = nowMs(); }

        housekeepingOwed = !housekeeping;
        if (housekeeping) {
            unsigned now = nowMs();
            lastHousekeepingMs = now;
            const AudioThread::Telemetry t = telemetryOf(audio);
            letHoldsRunOut(now, t);
            const bool wasTesting = selfTest().runs();
            selfTest().poll(selfTestFacts(now, t), ledWrite, playOneBeat);
            if (selfTest().runs() != wasTesting) pressesInFlight().note(flightRecord(frameNow(), FlightKind::SelfTestRuns, selfTest().runs() ? 1 : 0));
            if (selfTest().gaveTheLightsBack()) { leds.invalidate(); fullRefreshOwed = true; }
            if (!selfTest().ownsTheLights()) leds.refresh(now, grid, grid.liveEngaged(), ledWrite, audio ? t.looperLevel : nullptr, clock, audio ? t.save : SaveStatus{}, samplerPrepped(audio), samplerDrumsLoaded(audio));
            if (selfTest().ownsTheLights()) fullRefreshOwed = false;
            else if (!leds.drewLastRefresh()) leds.refreshBeatPads(now, grid, beatPadClockFrom(link), ledWrite);
            else fullRefreshOwed = false;
            const int64_t ledStartUs = monotonicMicros();
            flushLeds(now);
            const uint32_t ledUs = (uint32_t)(monotonicMicros() - ledStartUs);
            if (ledUs > windowLedMaxUs) windowLedMaxUs = ledUs;
            if (now - windowStartMs >= 1000) {
                g_midiInputMaxUs.store(windowInputMaxUs, std::memory_order_relaxed);
                g_midiLedMaxUs.store(windowLedMaxUs, std::memory_order_relaxed);
                std::string savedPairings;
                if (bleWriter.takeFound(savedPairings) && ble.adoptSavedPairings(savedPairings, monotonicRawMicros()))
                    fprintf(stderr, "[ble-midi] %d remembered keyboard(s) from the USB drive\n", ble.bonds().size());
                if (bluetoothBoard) publishBleStatus(ble.status());
                windowInputMaxUs = 0;
                windowLedMaxUs = 0;
                windowStartMs = now;
                if (labKeyboard.isOpen() && !labKeyboard.followSwitch()) ble.endLabLinks(monotonicRawMicros(), bleSink);
                else labKeyboard.followSwitch();
            }
        }
        if (deliberateClear.takeDue(monotonicRawMicros())) {
            currentPressMicros() = monotonicRawMicros();
            const int clearingSource = deliberateClear.source();
            auto clearAll = [&] { deliver(clearingSource, MidiMsg{ kNoteOn, kApcPadChannel, kApcBtnClearAllNote, 127 }, InputEdges::kPadLane); };
            if (std::any_of(bleSurfaces.begin(), bleSurfaces.end(), [&](const BleSurface& b) { return b.fromTheLab && b.source == clearingSource; })) asInjected(clearAll);
            else clearAll();
        }
        serveKeyboardClocks();
        serveLinkedKeyboards(housekeeping);
    }
    darkenControllers();
    bool saysGoodbye = std::any_of(surfaces.begin(), surfaces.end(), [](const auto& s) { return s->in && s->linkToKeyboard.open(); });
    for (auto& s : surfaces) if (s->in && s->out) s->linkToKeyboard.sayGoodbye([&](const uint8_t* midi, size_t n) { sendTo(s->out, midi, n); });
    for (int i = 0; i < kMaxBleLinks; i++) {
        saysGoodbye = saysGoodbye || bleSurfaces[(size_t)i].linkToKeyboard.open();
        bleSurfaces[(size_t)i].linkToKeyboard.sayGoodbye([&](const uint8_t* midi, size_t n) { ble.sendInTurn(i, midi, n, monotonicRawMicros()); });
    }
    for (const int64_t until = monotonicRawMicros() + kKeyboardGoodbyeMicros; saysGoodbye && monotonicRawMicros() < until;) {
        ble.finishSending(monotonicRawMicros());
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    ble.partWithKeyboards(monotonicRawMicros());
    for (const int64_t until = monotonicRawMicros() + kBleGoodbyeMicros; !ble.parted() && monotonicRawMicros() < until;) {
        pfds.clear();
        ble.appendPollFds(pfds);
        poll(pfds.data(), (nfds_t)pfds.size(), 10);
        ble.service(pfds.data(), pfds.size(), monotonicRawMicros(), bleSink);
    }
#else
    (void)ps;
#endif
}

}
