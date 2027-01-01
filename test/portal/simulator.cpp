#include "portal/portal_hook.h"
#include "control/counters.h"
#include "control/controller_profile.h"
#include "control/hold_table.h"
#include "control/sound_shelf.h"
#include "portal/keys_take.h"

#include <arpa/inet.h>
#include <poll.h>

#include <algorithm>
#include <atomic>
#include <unistd.h>
#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <thread>

namespace {
constexpr double kBpm = 120.0;
constexpr double kSampleRate = 48000.0;
constexpr double kBeatSamples = kSampleRate * 60.0 / kBpm;
constexpr double kPhraseBeats = 16.0;
constexpr double kLatencyUs = 7000.0;
constexpr int kApprovePad = 7;
constexpr int kShift = 0x62;
constexpr int kClearAll = 0x5B;
constexpr int kStopAll = 0x51;
constexpr int kTakeLight = 65;
enum TakeLight : uint8_t { kNoTake = 0, kTakeOnTrial = 5, kTakeKept = 3, kSampleReplaced = 1 };
TakeLight g_take = kNoTake;

struct Loop { bool recording = false, playing = false, content = false; double beats = 4.0; };
std::mutex g_lock;
float g_inputDial[2] = {0.5f, 0.5f};
Loop g_loop[20], g_cleared[20];
bool g_shift = false, g_sustain = false;
int g_bank = 0;
const aloop::KeyHarmony g_harmony = [] {
    aloop::KeyHarmony keys;
    keys.pressChord(11);
    keys.scaleAt(0.3f);
    keys.rootIs(6);
    return keys;
}();
int g_held = -1;
float g_heldDial[8] = {}, g_heldRest[8] = { 0.75f, 0.5f, 0, 0, 0.5f, 0, 0, 0.2f };
float g_dial[8] = { 0, 0, 0.5f, 0, 0, 1, 0, 0.5f };
std::atomic<bool> g_keep{true};
std::atomic<bool> g_handOnApprovePad{false};

bool handMessage(unsigned& status, unsigned& number, unsigned& value) {
    static std::string typed;
    char bytes[256];
    for (pollfd in{ 0, POLLIN, 0 }; poll(&in, 1, 0) == 1;) {
        const ssize_t got = read(0, bytes, sizeof bytes);
        if (got <= 0) break;
        typed.append(bytes, (size_t)got);
    }
    const size_t end = typed.find('\n');
    if (end == std::string::npos) return false;
    const bool whole = sscanf(typed.substr(0, end).c_str(), "%x %x %x", &status, &number, &value) == 3;
    typed.erase(0, end + 1);
    return whole;
}
std::atomic<int> g_controllers{1};
std::atomic<uint32_t> g_messages{0};

double beatAt(double us) { return us * kBpm / 60e6; }
const bool g_hasShelf = getenv("SIM_SHELF") != nullptr;
int g_shelfFamily = 0;
aloop::ShelfPlace g_sound, g_kit;
const uint8_t g_shape = (uint8_t)atoi(getenv("SIM_SHAPE") ? getenv("SIM_SHAPE") : "0");
const uint32_t g_turns = (uint32_t)atoi(getenv("SIM_TURNS") ? getenv("SIM_TURNS") : "0");
const uint8_t g_coming = (uint8_t)atoi(getenv("SIM_COMING") ? getenv("SIM_COMING") : "0");
const uint8_t g_buildBarsX8 = (uint8_t)atoi(getenv("SIM_BUILD") ? getenv("SIM_BUILD") : "0");
int looperOfPad(int note) { return note < 40 && note % 8 >= 2 && note % 8 <= 5 ? note / 8 * 4 + note % 8 - 2 : -1; }
}

namespace aloop {
BleMidiStatus bleMidiStatus() {
    static BleMidiStatus s = [] {
        BleMidiStatus first;
        if (!getenv("SIM_BLUETOOTH")) return first;
        first.radio = BleRadio::Idle;
        first.bonds = 1;
        snprintf(first.keyboards[0].name, sizeof first.keyboards[0].name, "SMK-37 Pro");
        first.nearbyCount = 1;
        first.nearby[0].address[0] = 0x0A;
        first.nearby[0].addressType = 1;
        snprintf(first.nearby[0].name, sizeof first.nearby[0].name, "Piano \xE9|2");
        return first;
    }();
    if (s.radio == BleRadio::Unsupported) return s;
    bleRequests().take([] { s.pairing = BlePairing::NeedsPasskey; }, [] { s.pairing = BlePairing::Idle; },
                       [](uint32_t digits) { s.pairing = digits == 123456 ? BlePairing::Paired : BlePairing::Failed; }, [](const BleKeyboard&) { s.bonds = 0; },
                       [](const BleKeyboard& k) { if (k.address[0] == 0x0A && k.addressType == 1) s.pairing = BlePairing::Connecting; });
    return s;
}
AudioThread::Telemetry AudioThread::snapshotTelemetryWithoutBeatMark() const {
    Telemetry t;
    std::lock_guard<std::mutex> hold(g_lock);
    const double now = (double)PortalSurface::nowUs();
    t.blockOutputUs = now + kLatencyUs;
    t.outputLatencyUs = kLatencyUs + 200.0 * std::sin(now / 1e5);
    const double beat = beatAt(t.blockOutputUs);
    t.recordedBeats = (float)kPhraseBeats;
    t.masterLenSamples = (float)(kPhraseBeats * kBeatSamples);
    t.masterPhaseSamples = std::fmod(beat, kPhraseBeats) * kBeatSamples;
    t.bpm = kBpm;
    t.linkPeers = 1;
    t.linkSynced = true;
    t.poolChunks = 1000;
    t.poolFreeChunks = 720;
    t.poolLocked = true;
    t.servoRoundTripSamples = 256.0f;
    t.quantAllBeats = 0.0f;
    t.fxBank = (float)g_bank;
    t.keyHarmony = g_harmony.packed();
    t.sustainCmd = g_sustain ? 1.0f : 0.0f;
    t.synthReady = true;
    const double pulse = std::exp(-4.0 * std::fmod(beat, 1.0));
    t.inPeak = (float)(0.2 + 0.3 * pulse);
    for (int c = 0; c < 2; c++) {
        t.inputPeak[c] = std::min(1.0f, t.inPeak * 4.0f * g_inputDial[c] * g_inputDial[c]);
    }
    t.outPeak = (float)(0.1 + 0.6 * pulse);
    static uint64_t clipped = 0;
    if (g_inputDial[0] > 0.999f) clipped++;
    t.masterWouldClipSamples = clipped;
    t.masterPeak = t.outPeak;
    for (int c = 0; c < 4; c++) t.coreBusyPct[c] = (float)(18 + 9 * c + 4 * std::sin(now / 1e6 + c));
    for (int lp = 0; lp < Telemetry::kLoopers; lp++) {
        const Loop& l = g_loop[lp];
        t.looperRec[lp] = l.recording;
        t.looperPlay[lp] = l.playing;
        t.looperHasContent[lp] = l.content;
        t.looperVol[lp] = 1.0f;
        t.looperWrapLen[lp] = l.content ? (float)(l.beats * kBeatSamples) : 0.0f;
        t.looperReadPos[lp] = (float)(std::fmod(beat, l.beats) * kBeatSamples);
        t.looperLevel[lp] = l.playing ? (float)(0.05 + 0.5 * std::exp(-3.0 * std::fmod(beat * (1 + lp % 3), 1.0))) : 0.0f;
    }
    return t;
}
LinkBridge::LinkBridge() {}
LinkBridge::~LinkBridge() {}
LinkSnapshot LinkBridge::audioRead() const {
    LinkSnapshot s;
    s.phaseValid = true;
    s.synced = true;
    s.bpm = kBpm;
    s.captureMicros = PortalSurface::nowUs();
    s.beat = beatAt((double)s.captureMicros);
    return s;
}
}

namespace {
bool shelfIsInHand() { return g_hasShelf && (g_held == (int)aloop::Hold::Live || g_held == (int)aloop::Hold::Drum); }
bool shelfTakes(int note) {
    const int lp = looperOfPad(note), family = note % 8 == 7 && note > 8 && note < 40 ? 4 - note / 8 : -1;
    if (!shelfIsInHand() || (lp < 0 && family < 0)) return false;
    const bool isSound = g_held == (int)aloop::Hold::Live;
    if (family >= 0) g_shelfFamily = isSound ? g_shelfFamily / 4 * 4 + family : family;
    else if (isSound && lp < 4) g_shelfFamily = lp * 4;
    else if (lp >= (isSound ? 4 : 16)) (isSound ? g_sound : g_kit) = { g_shelfFamily, (4 - lp / 4) * 4 + lp % 4 };
    return true;
}
void press(int note) {
    if (shelfTakes(note)) return;
    const int lp = looperOfPad(note);
    if (note == kShift) g_shift = true;
    if (note >= 67 && note <= 69) g_bank = note - 67;
    if (note == kClearAll) {
        for (int i = 0; i < 20; i++) {
            if (g_shift) g_loop[i] = g_cleared[i];
            else { g_cleared[i] = g_loop[i]; g_loop[i] = Loop{}; }
        }
    }
    if (lp < 0) return;
    Loop& l = g_loop[lp];
    if (!l.content && !l.recording) l.recording = true;
    else if (l.recording) { l.recording = false; l.content = l.playing = true; }
    else l.playing = !l.playing;
}

aloop::SelfTestFacts selfTestFacts() {
    aloop::SelfTestFacts f;
    f.rawMicros = aloop::PortalSurface::nowUs();
    f.nowMs = (unsigned)(f.rawMicros / 1000);
    f.samplesPlayed = (uint64_t)((double)f.rawMicros * kSampleRate / 1e6);
    f.outPeak = 0.5f;
    f.poolLocked = f.linkRuns = f.drumsLoaded = f.controllerIsThere = f.controllerHasTheFullGrid = true;
    f.poolChunks = 1000;
    f.poolFreeChunks = 720;
    f.linkPeers = 1;
    f.somethingPlays = std::any_of(g_loop, g_loop + 20, [](const Loop& l) { return l.content || l.recording; });
    return f;
}
void surfaceThread() {
    using namespace aloop;
    PortalSurface& s = portalSurface();
    s.attach();
    const char* const profile = getenv("SIM_SURFACE");
    const char* const heldLoop = getenv("SIM_HELD_LOOP");
    const char* const padPage = getenv("SIM_SURFACE_PAGE");
    const uint8_t surface = profile ? (uint8_t)atoi(profile) : kPortalNoSurface, surfacePage = padPage ? (uint8_t)atoi(padPage) : 0;
    int64_t letGoAtUs = 0;
    while (g_keep) {
        pollfd wait{ remoteMidiQueue().wakeFd(), POLLIN, 0 };
        poll(&wait, 1, 33);
        if (wait.revents) remoteMidiQueue().clearWake();
        std::lock_guard<std::mutex> hold(g_lock);
        s.drain([&](const PortalControl& c) {
            g_messages++;
            if (c.kind == PortalControl::Kind::Dial) { s.handTurned(c.bytes[0]); (g_held < 0 ? g_dial : g_heldDial)[c.bytes[0]] = (float)c.dial / 65535.0f; return; }
            if (c.kind == PortalControl::Kind::ReleaseAll) {
                g_shift = false;
                g_held = -1;
                for (int channel = 0; channel < 2; channel++) {
                    uint8_t down[16];
                    s.copyPressed(channel, down);
                    for (int note = 0; note < 128; note++) {
                        if (!(down[note >> 3] & 1 << (note & 7))) continue;
                        s.notePressed((uint8_t)channel, (uint8_t)note, false);
                        s.approvalSees(0x80, (uint8_t)channel, (uint8_t)note, 0, kApprovePad, PortalApprover::Hand);
                    }
                }
                return;
            }
            const uint8_t type = c.bytes[0] & 0xF0, channel = c.bytes[0] & 15;
            if (selfTest().takes(MidiMsg{ type, channel, c.bytes[1], c.bytes[2] })) return;
            MidiMsg mapped[2];
            s.mapInput(1, "Simulated keys", MidiMsg{ type, channel, c.bytes[1], c.bytes[2] }, mapped, [&] { mapped[0] = MidiMsg{ type, channel, c.bytes[1], c.bytes[2] }; return 1; });
            s.approvalSees(type, channel, c.bytes[1], c.bytes[2], kApprovePad, PortalApprover::PageOrHand);
            const bool on = type == 0x90 && c.bytes[2];
            if (type != 0xB0) s.notePressed(channel, c.bytes[1], on);
            for (const HoldRow& row : kHoldTable) {
                if (type == 0xB0 || channel != 0 || (row.held == Hold::Repeat ? c.bytes[1] < 82 || c.bytes[1] > 86 : row.button != c.bytes[1])) continue;
                if (on) { g_held = (int)row.held; std::copy(g_heldRest, g_heldRest + 8, g_heldDial); }
                else if (g_held == (int)row.held) g_held = -1;
            }
            if (channel == 0 && c.bytes[1] == kStopAll) { printf(on ? "stop all held\n" : "stop all let go\n"); fflush(stdout); }
            if (type == 0xB0 && c.bytes[1] == 64) g_sustain = c.bytes[2] >= 64;
            else if (aloop::isKeysTakeKey(channel, c.bytes[1])) {
                if (c.bytes[1] == aloop::kKeysTakeKeepNote) { if (on) g_take = kTakeKept; }
                else g_take = on ? kTakeOnTrial : g_take == kTakeKept ? kSampleReplaced : kNoTake;
            }
            else if (channel == 0 && on) press(c.bytes[1]);
            else if (channel == 0 && c.bytes[1] == kShift) g_shift = false;
        });
        selfTest().poll(selfTestFacts(), [](int, uint8_t) {}, [](int, bool) {});
        const auto byHand = [&](uint8_t status, uint8_t number, uint8_t value) {
            s.approvalSees((uint8_t)(status & 0xF0), (uint8_t)(status & 15), number, value, kApprovePad, PortalApprover::Hand);
            printf("instrument got %02x %02x %02x\n", status, number, value);
            fflush(stdout);
        };
        for (unsigned status, number, value; handMessage(status, number, value);) byHand((uint8_t)status, (uint8_t)number, (uint8_t)value);
        if (g_handOnApprovePad.exchange(false)) {
            byHand(0x90, kApprovePad, 127);
            letGoAtUs = PortalSurface::nowUs() + PortalSurface::kApprovalHoldUs + 100000;
        }
        if (letGoAtUs && PortalSurface::nowUs() >= letGoAtUs) {
            letGoAtUs = 0;
            byHand(0x80, kApprovePad, 0);
        }
        for (int n = 0; n < 40; n++) {
            const int lp = looperOfPad(n);
            const Loop* l = lp >= 0 ? &g_loop[lp] : nullptr;
            const bool saved = g_shift && (n == 32 || n == 25);
            s.noteLed(n, saved ? 5 : l && g_shift && !l->content && g_cleared[lp].content ? 2 : !l ? (n == 6 || n == 14 || n == 22 ? 1 : 0) : l->recording ? 3 : l->playing ? 1 : l->content ? 5 : 0);
        }
        s.noteLed(kTakeLight, g_take);
        s.noteLed(kApprovePad, s.approval() != PortalApproval::Pending ? 0 : s.approvalArmed() ? 1 : 2);
        uint8_t there = 0;
        for (int d = 0; d < 8; d++) {
            if (g_held >= 0 && kHoldTable[g_held].dials[d].picture != Picture::Dark) there |= (uint8_t)(1u << d);
            s.publishDial(d, g_held < 0 ? g_dial[d] : g_heldDial[d]);
            s.publishRest(d, g_held < 0 ? g_dial[d] : g_heldRest[d]);
        }
        s.publishHold(g_held < 0 ? kPortalNoHold : (uint8_t)g_held, there);
        auto numberOr = [](int number) { return number < 0 ? kPortalNoShelf : (uint8_t)number; };
        s.publishShelf(shelfIsInHand() ? (uint8_t)g_shelfFamily : kPortalNoShelf, !shelfIsInHand() ? 0 : g_held == (int)Hold::Live ? (uint16_t)(g_shelfFamily ? 0x0337 : 0xFFFF) : 0x000F, numberOr(soundNumberOf(g_sound)), numberOr(kitNumberOf(g_kit)));
        const int place = aloop::soundPlaceOf(g_sound);
        s.publishSoundPlace(place < 0 ? kPortalNoPlace : (uint16_t)place, g_shape);
        s.publishComing(g_turns, kPortalNoArrangement, g_coming, g_buildBarsX8);
        s.publishSurface(surface, surfacePage);
        s.publishMoves(1u << 5);
        s.publishTargets(heldLoop && g_held >= 0 ? 1u << atoi(heldLoop) : 0u, false);
        for (int p = 0; heldLoop && p < kPortalMovePoints; p++) s.publishMovePoint(5, p, 0.5f + 0.45f * std::sin(6.2831853f * (float)p / (kPortalMovePoints - 1)));
        if (s.watched()) s.publishPage((PortalDialPage)(g_bank * 2), (g_shift ? (uint32_t)kPortalShiftHeld : 0u) | (std::any_of(g_cleared, g_cleared + 20, [](const Loop& l) { return l.content; }) ? (uint32_t)kPortalUndoAvailable : 0u), (uint8_t)g_controllers.load());
    }
}
}

int main(int argc, char** argv) {
    const std::string run = argc > 1 ? argv[1] : "/tmp/aloop-sim";
    const int statusPort = argc > 2 ? atoi(argv[2]) : 14445;
    signal(SIGTERM, [](int) { g_keep = false; });
    signal(SIGINT, [](int) { g_keep = false; });
    signal(SIGUSR1, [](int) { g_handOnApprovePad = true; });
    signal(SIGUSR2, [](int) { g_controllers = !g_controllers; });
    if (const char* const there = getenv("SIM_CONTROLLERS")) g_controllers = atoi(there);
    for (int i : { 0, 1, 4, 9 }) { g_loop[i].content = g_loop[i].playing = true; g_loop[i].beats = i == 4 ? 8 : i == 9 ? 16 : 4; }
    g_loop[5].content = true;
    aloop::AudioThread audio;
    aloop::LinkBridge link;
    aloop::PortalHook hook;
    hook.inputLevelsAre([](int input) { std::lock_guard<std::mutex> hold(g_lock); return g_inputDial[input]; }, [](int input, float dial) { std::lock_guard<std::mutex> hold(g_lock); g_inputDial[input] = dial; });
    hook.countersAre([] {
        aloop::CounterFacts f;
        f.missedBlocks = 3;
        f.longestBlockMicros = 1900;
        f.blockMicros = 2667;
        return aloop::countersSay(f);
    });
    hook.start(&audio, &link, (int)kSampleRate, [](int64_t us) { printf("clock lead %lld us\n", (long long)us); fflush(stdout); }, run + "/portal.sock");
    const int status = socket(AF_INET, SOCK_DGRAM | SOCK_NONBLOCK, 0);
    sockaddr_in at{};
    at.sin_family = AF_INET;
    at.sin_port = htons((uint16_t)statusPort);
    at.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (hook.fd() < 0 || bind(status, (sockaddr*)&at, sizeof at) != 0) return 1;
    std::thread surface(surfaceThread);
    printf("simulator ready\n");
    fflush(stdout);
    while (g_keep) {
        pollfd wait[2] = { { hook.fd(), POLLIN, 0 }, { status, POLLIN, 0 } };
        if (poll(wait, 2, 200) <= 0) continue;
        if (wait[0].revents) hook.serve();
        if (wait[1].revents) {
            char ask[64];
            sockaddr_in from{};
            socklen_t length = sizeof from;
            if (recvfrom(status, ask, sizeof ask, 0, (sockaddr*)&from, &length) < 0) continue;
            char json[200];
            const int n = snprintf(json, sizeof json, "{\"wifi\":\"ap\",\"xruns\":0,\"link\":{\"synced\":true,\"bpm\":120.0,\"peers\":1},\"midi\":{\"events\":%u}}", g_messages.load());
            sendto(status, json, (size_t)n, 0, (sockaddr*)&from, length);
        }
    }
    surface.join();
    hook.stop();
    return 0;
}
