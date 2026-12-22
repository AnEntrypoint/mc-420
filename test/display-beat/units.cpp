#include "display/beat_line.h"
#include "display/drivers.h"
#include "display/gui.h"
#include "display/hotplug.h"
#include "display/kms_screen.h"
#include "display/text_layout.h"
#include "dsp/shown_state.h"

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>

#include <chrono>
#include <cstdio>
#include <deque>
#include <random>

using namespace aloop;

#define SAME_IOCTL(ours, theirs) static_assert(kms::ours == theirs, #theirs)
SAME_IOCTL(kGetCap, DRM_IOCTL_GET_CAP);
SAME_IOCTL(kSetMaster, DRM_IOCTL_SET_MASTER);
SAME_IOCTL(kGetResources, DRM_IOCTL_MODE_GETRESOURCES);
SAME_IOCTL(kSetCrtc, DRM_IOCTL_MODE_SETCRTC);
SAME_IOCTL(kGetEncoder, DRM_IOCTL_MODE_GETENCODER);
SAME_IOCTL(kGetConnector, DRM_IOCTL_MODE_GETCONNECTOR);
SAME_IOCTL(kRemoveFb, DRM_IOCTL_MODE_RMFB);
SAME_IOCTL(kPageFlip, DRM_IOCTL_MODE_PAGE_FLIP);
SAME_IOCTL(kCreateDumb, DRM_IOCTL_MODE_CREATE_DUMB);
SAME_IOCTL(kMapDumb, DRM_IOCTL_MODE_MAP_DUMB);
SAME_IOCTL(kDestroyDumb, DRM_IOCTL_MODE_DESTROY_DUMB);
SAME_IOCTL(kAddFb2, DRM_IOCTL_MODE_ADDFB2);
static_assert(kms::kFormatRgb565 == DRM_FORMAT_RGB565 && kms::kFormatXrgb8888 == DRM_FORMAT_XRGB8888);
static_assert(kms::kCapDumbBuffer == DRM_CAP_DUMB_BUFFER && kms::kCapTimestampMonotonic == DRM_CAP_TIMESTAMP_MONOTONIC);
static_assert(kms::kPageFlipEvent == DRM_MODE_PAGE_FLIP_EVENT && kms::kEventFlipComplete == DRM_EVENT_FLIP_COMPLETE);
static_assert(kms::kModeTypePreferred == DRM_MODE_TYPE_PREFERRED && kms::kModeFlagInterlace == DRM_MODE_FLAG_INTERLACE);
static_assert(sizeof(kms::VblankEvent) == sizeof(drm_event_vblank) && offsetof(kms::VblankEvent, seconds) == offsetof(drm_event_vblank, tv_sec));
static_assert(offsetof(kms::Crtc, mode) == offsetof(drm_mode_crtc, mode) && offsetof(kms::Crtc, fbId) == offsetof(drm_mode_crtc, fb_id));
static_assert(offsetof(kms::GetConnector, connection) == offsetof(drm_mode_get_connector, connection));
static_assert(offsetof(kms::GetConnector, encoderId) == offsetof(drm_mode_get_connector, encoder_id));
static_assert(offsetof(kms::ModeInfo, type) == offsetof(drm_mode_modeinfo, type) && offsetof(kms::ModeInfo, vtotal) == offsetof(drm_mode_modeinfo, vtotal));
static_assert(offsetof(kms::AddFb2, modifier) == offsetof(drm_mode_fb_cmd2, modifier) && offsetof(kms::CreateDumb, size) == offsetof(drm_mode_create_dumb, size));

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("%-86s %s\n", what, ok ? "PASS" : "FAIL");
    if (!ok) g_failures++;
}

DisplayStatus wander(DisplayStatus s, std::mt19937& rng) {
    const auto unit = [&] { return std::uniform_real_distribution<float>(0.0f, 1.0f)(rng); };
    for (unsigned changes = rng() % 4; changes; changes--) {
        LooperCell& cell = s.loopers[rng() % DisplayStatus::kLoopers];
        switch (rng() % 16) {
            case 0: s.transport = (Transport)(rng() % 4); break;
            case 1: s.phraseBeats = (int)(rng() % 70); s.beat = s.phraseBeats ? (int)(rng() % (unsigned)s.phraseBeats) + 1 : 0; break;
            case 2: s.phrase01 = unit(); break;
            case 3: s.pulse = !s.pulse; break;
            case 4: cell.state = (LooperState)(rng() % 4); break;
            case 5: cell.level = unit() * unit(); break;
            case 6: cell.progress = unit(); break;
            case 7: s.blink = !s.blink; break;
            case 8: s.alertLevel = (AlertLevel)(rng() % 3); snprintf(s.alert, sizeof s.alert, "XRUN %u", (unsigned)(rng() % 12)); break;
            case 9: s.bpm = unit() < 0.2f ? 0.0 : 60.0 + 100.0 * unit(); break;
            case 10: s.inLevel = unit() * unit(); s.outLevel = unit() * unit(); break;
            case 11: s.fxBank = (int)(rng() % 3); s.muted = rng() & 1; break;
            case 12: s.shift = rng() & 1; s.synth = rng() & 1; s.inputRec[rng() & 1] = rng() & 1; break;
            case 13: s.cpuPct = 100.0f * unit(); s.poolFreePct = 100.0f * unit(); break;
            case 14: s.xruns += rng() % 2; s.linkPeers = (int)(rng() % 3); break;
            default: s.recSeconds = 60.0f * unit(); s.recLooper = (int)(rng() % 20); s.usbRec = rng() & 1; break;
        }
    }
    return s;
}

void painterMatchesFullRedraw() {
    std::mt19937 rng(420);
    GuiPainter painter;
    Canvas kept(kGuiWidth, kGuiHeight), fresh(kGuiWidth, kGuiHeight), before(kGuiWidth, kGuiHeight);
    DisplayStatus s;
    int wrong = 0, silentChanges = 0;
    for (int i = 0; i < 100000; i++) {
        s = wander(s, rng);
        before = kept;
        const bool changed = painter.paint(s, kept);
        drawGui(s, fresh);
        const size_t bytes = (size_t)kGuiWidth * kGuiHeight;
        if (std::memcmp(kept.pixels(), fresh.pixels(), bytes) != 0) wrong++;
        if (!changed && std::memcmp(kept.pixels(), before.pixels(), bytes) != 0) silentChanges++;
    }
    check(wrong == 0, "100000 random status changes: repainted regions equal a full redraw");
    check(silentChanges == 0, "the painter reports every pixel change");
}

void beatsFallOnTheLine() {
    AudioThread::Telemetry t;
    t.recordedBeats = 8.0f;
    t.masterPhaseBeats = 7.9f;
    t.bpm = 120.0;
    t.blockOutputUs = 1e6;
    const BeatLine line = beatLineOf(t, 48000, 0.0);
    const double top = line.nextEdgeAfter(1e6);
    check(std::fabs(top - 1.05e6) < 2.0, "the loop top is predicted from the block's heard time");
    DisplayStatus s;
    s.transport = Transport::Playing;
    placeOnBeatLine(s, t, line, 48000, top - 1000.0);
    check(s.beat == 8 && !s.pulse, "1 ms before the loop top the screen still shows beat 8");
    placeOnBeatLine(s, t, line, 48000, top);
    check(s.beat == 1 && s.pulse && s.phrase01 < 0.001f, "at the loop top it shows beat 1, pulsing");
    check(std::fabs(line.nextEdgeAfter(top + 50.0) - top - 120000.0) < 2.0, "the pulse ends 120 ms later at 120 bpm");
    AudioThread::Telemetry link;
    link.linkPeers = 1;
    link.beatMarkValid = true;
    link.beatMarkIndex = 2;
    link.beatMarkLateMs = 400.0;
    link.beatMarkMsToNext = 100.0;
    const BeatLine metronome = beatLineOf(link, 48000, 5e6);
    check(metronome.beats == 4 && std::fabs(metronome.nextEdgeAfter(5e6) - 5.1e6) < 2.0, "with peers and no loop the Link beat is the metronome");
    check(!beatLineOf(AudioThread::Telemetry{}, 48000, 0.0).running(), "no loop and no peer is no beat");
}

AudioThread::Telemetry playingBlock(uint64_t block, double bpm) {
    AudioThread::Telemetry t;
    t.audioSampleCount = block * 64;
    t.blockOutputUs = 1e9 + (double)block * 64.0 / 0.048;
    t.bpm = bpm;
    t.recordedBeats = 8.0f;
    t.masterPhaseBeats = (float)std::fmod((double)block * 64.0 / 0.048 * bpm / 60e6, 8.0);
    t.looperHasContent[0] = t.looperPlay[0] = true;
    t.sustainGate = 1.0f;
    t.inPeak = block % 100 == 0 ? 0.5f : 0.01f;
    t.outPeak = 0.1f * (float)(block % 7);
    t.coreBusyPct[3] = (float)(block % 90);
    t.xruns = block / 50;
    return t;
}

void onlyShownChangesWakeTheScreens() {
    ShownState state;
    state.publish(playingBlock(0, 127.3), 48000);
    int wakes = 0;
    const uint64_t blocks = 100000;
    for (uint64_t b = 1; b < blocks; b++) wakes += state.publish(playingBlock(b, 127.3), 48000);
    check(wakes == 0, "133 s of a steady loop with moving meters, load and xruns wakes no screen");
    AudioThread::Telemetry t = playingBlock(blocks, 127.3);
    t.looperRec[6] = true;
    check(state.publish(t, 48000) && !state.publish(t, 48000), "a recording start wakes the screens once");
    t = playingBlock(blocks + 1, 127.3);
    t.looperRec[6] = true;
    t.masterPhaseBeats = (float)std::fmod(t.masterPhaseBeats + 0.1, 8.0);
    check(state.publish(t, 48000), "a phase jump of a tenth of a beat wakes the screens");
    check(state.publish(playingBlock(blocks + 2, 120.0), 48000), "a tempo change wakes the screens");
    ShownState peaks;
    peaks.publish(playingBlock(100, 127.3), 48000);
    peaks.publish(playingBlock(101, 127.3), 48000);
    check(peaks.heldInPeak() > 0.49f, "a one-block peak is still held a block later");
    const uint32_t seen = peaks.generation();
    peaks.wake();
    const auto before = std::chrono::steady_clock::now();
    peaks.waitUntil(seen, 1e15);
    check(std::chrono::steady_clock::now() - before < std::chrono::seconds(1), "a change between the look and the wait is not slept through");
    std::vector<AudioThread::Telemetry> steady;
    for (uint64_t b = 0; b < 512; b++) steady.push_back(playingBlock(b, 127.3));
    double best = 1e9;
    for (int run = 0; run < 50; run++) {
        const auto start = std::chrono::steady_clock::now();
        for (const auto& block : steady) state.publish(block, 48000);
        best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / (double)steady.size());
    }
    std::printf("the audio thread's compare costs %.0f ns a block\n", best);
}

void aStoppedLoopShowsNoBeat() {
    AudioThread::Telemetry t = playingBlock(5, 120.0);
    DisplayStatus s;
    s.transport = Transport::Stopped;
    check(!beatIsShown(s, t), "stopped loops without a peer have no beat to wake for");
    t.linkPeers = 1;
    check(beatIsShown(s, t), "with a Link peer the beat stays up while stopped");
    s.transport = Transport::Recording;
    t.recordedBeats = 0.0f;
    check(!beatIsShown(s, t), "the first take shows its seconds, not a beat");
    s.transport = Transport::Stopped;
    s.phraseBeats = 8;
    restOffTheBeat(s);
    check(layoutText(s, 16, 2)[0].compare(6, 3, "-/8") == 0, "a stopped phrase keeps its length on screen");
}

void clockHoldsThePhase() {
    VblankClock clock;
    clock.start(16667.0, 0.0);
    std::mt19937 rng(1);
    const double truePeriod = 16670.0;
    for (int n = 1; n < 2000; n += 1 + (int)(rng() % 3)) clock.observe((double)n * truePeriod + std::uniform_real_distribution<double>(-60.0, 60.0)(rng));
    check(std::fabs(clock.atOrAfter(2030.0 * truePeriod - 5000.0) - 2030.0 * truePeriod) < 150.0, "30 vblanks ahead stay within 150 us under 60 us stamp jitter");
}

kms::ModeInfo mode(int w, int h, int hz, bool preferred, bool interlaced = false) {
    kms::ModeInfo m{};
    m.hdisplay = (uint16_t)w;
    m.vdisplay = (uint16_t)h;
    m.htotal = (uint16_t)(w + 200);
    m.vtotal = (uint16_t)(h + 40);
    m.clock = (uint32_t)((long)m.htotal * m.vtotal * hz / 1000);
    m.type = preferred ? kms::kModeTypePreferred : 0;
    m.flags = interlaced ? kms::kModeFlagInterlace : 0;
    return m;
}

void modesAreChosenForScanoutCost() {
    const kms::ModeInfo* m = chooseKmsMode({mode(3840, 2160, 60, true), mode(1920, 1080, 50, false), mode(1920, 1080, 60, false), mode(1920, 1080, 60, false, true)});
    check(m && m->hdisplay == 1920 && !(m->flags & kms::kModeFlagInterlace) && kmsModePeriodUs(*m) < 17000.0, "a 4K monitor runs at 1080p60 progressive");
    m = chooseKmsMode({mode(1920, 1080, 60, false), mode(1280, 800, 60, true)});
    check(m && m->hdisplay == 1280, "a smaller native mode wins over a larger scaled one");
    check(chooseKmsMode({mode(160, 128, 60, true)}) == nullptr, "a mode too small for the GUI is refused");
}

class MoModule : public ByteLink {
public:
    MoModule(int baud, int fastest, bool answers) : device(baud), fastest(fastest), answers(answers) {}
    int device, fastest, host = 0;
    bool answers;
    std::deque<uint8_t> replies;
    bool write(const uint8_t* d, size_t n) override {
        if (host != device) return true;
        if (n == 2 && d[0] == 0xFE && d[1] == 0x37 && answers) replies.push_back(0x08);
        if (n == 3 && d[0] == 0xFE && d[1] == 0x39) {
            const int to = d[2] == 0x08 ? 115200 : d[2] == 0x10 ? 57600 : d[2] == 0x33 ? 19200 : 0;
            if (to && to <= fastest) device = to;
        }
        return true;
    }
    int read(uint8_t* d, size_t, int) override {
        if (replies.empty()) return 0;
        *d = replies.front();
        replies.pop_front();
        return 1;
    }
    void sleepUs(int) override {}
    bool setBaud(int b) override { host = b; return true; }
};

int raised(MoModule m, int wanted) {
    MatrixOrbital mo(m, 16, 2);
    const int baud = mo.raiseBaud(wanted);
    return baud == m.host && (m.host == m.device || !m.answers) ? baud : -1;
}

void matrixOrbitalFindsItsBaud() {
    check(raised({19200, 115200, true}, 115200) == 115200, "a factory module is raised to 115200");
    check(raised({115200, 115200, true}, 115200) == 115200, "a module left at 115200 is found there");
    check(raised({19200, 57600, true}, 115200) == 19200, "a module that refuses 115200 stays at 19200");
    check(raised({9600, 115200, true}, 19200) == 19200, "a chosen baud is set from another speed");
    check(raised({19200, 115200, false}, 115200) == 19200, "a module that never answers is driven at 19200");
}

}

int main() {
    painterMatchesFullRedraw();
    beatsFallOnTheLine();
    onlyShownChangesWakeTheScreens();
    aStoppedLoopShowsNoBeat();
    clockHoldsThePhase();
    modesAreChosenForScanoutCost();
    matrixOrbitalFindsItsBaud();
    const char event[] = "add@/devices/x\0ACTION=add\0SUBSYSTEM=drm\0HOTPLUG=1";
    check(ueventNames(event, sizeof event, "SUBSYSTEM=drm") && !ueventNames(event, sizeof event, "SUBSYSTEM=tty"), "uevent fields are matched whole");
    std::printf("display-beat units: %s\n", g_failures ? "FAIL" : "PASS");
    return g_failures ? 1 : 0;
}
