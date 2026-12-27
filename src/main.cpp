#include "dsp/alsa_device_select.h"
#include "dsp/audio_thread.h"
#include "dsp/boot_marks.h"
#include "dsp/cpu_class.h"
#include "dsp/input_level.h"
#include "dsp/surge_synth.h"
#include "link/grid_share.h"
#include "link/link_bridge.h"
#include "link/link_network.h"
#include "control/hardware_watchdog.h"
#include "control/stop_signals.h"
#include "control/telemetry.h"
#include "control/midi.h"
#include "control/apc_grid.h"
#include "control/remote_control.h"
#include "control/remote_midi.h"
#include "storage/remote_token.h"
#include "control/midi_clock.h"
#include "control/clock_routing.h"
#include "control/controller_registry.h"
#include "control/control_loop.h"
#include "control/inject_gate.h"
#include "display/display.h"
#include "portal/portal_hook.h"

#include <sys/mman.h>
#include <sys/reboot.h>
#include <cerrno>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <atomic>
#include <thread>
#include <unistd.h>
#include <dirent.h>
#include <sched.h>

namespace {
std::atomic<bool> g_run{true};
void onSignal(int) { g_run.store(false); }
constexpr auto kLongestGoodbyeBeforeReboot = std::chrono::milliseconds(1500);

void rebootOnceSaidGoodbye(const std::atomic<bool>& saidGoodbye) {
    const auto until = std::chrono::steady_clock::now() + kLongestGoodbyeBeforeReboot;
    while (!saidGoodbye.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    sync();
    reboot(RB_AUTOBOOT);
    fprintf(stderr, "[remote] reboot(2) failed: %s (need CAP_SYS_BOOT?)\n", strerror(errno));
}
std::atomic<bool> g_tapDumpRequested{false};
void onTapSignal(int) { g_tapDumpRequested.store(true); }
constexpr const char* kDebugTapPath = "/tmp/aloop-tap";

struct CoreLayout { int home; int user; int control; };

CoreLayout defaultCoreLayout(int cores) {
    if (cores >= 4) return { 1, 3, 2 };
    if (cores == 3) return { 1, 2, 0 };
    if (cores == 2) return { 1, 1, 0 };
    return { 0, 0, 0 };
}

int g_controlCore = 0;
constexpr int64_t kControlTickMicros = 200000;
constexpr uint64_t kTicksPerRouteFollow = 10;
constexpr uint64_t kTicksPerNetworkPoll = 5;
int64_t g_midiClockLeadMicros = aloop::kLeadOfTheDevice;

aloop::MidiClockWiring clockWiringFor(const aloop::LinkBridge& link) {
    aloop::MidiClockWiring wiring;
    wiring.timeline = [&link] {
        const aloop::LinkSnapshot s = link.clockRead();
        aloop::ClockTimeline line;
        line.valid = s.phaseValid;
        line.beat = s.beat;
        line.atMicros = s.captureMicros;
        line.bpm = s.bpm;
        line.loopBeats = s.playedLoopBeats;
        line.gridSeq = s.rebaseSeq;
        return line;
    };
    wiring.controlSurfaceCard = aloop::controlSurfaceCard;
    wiring.ko2Card = [] { return aloop::cardIndexNamed(aloop::ko2DeviceMatchConfig()); };
    wiring.outputs = [](int surfaceCard, int ko2Card) {
        return aloop::clockOutputPorts(aloop::clockOutputCards(ko2Card, surfaceCard, 8, aloop::cardIsKnownController));
    };
    return wiring;
}

void pinLinkThreadsToControlCore(int controlCore) {
    DIR* d = opendir("/proc/self/task");
    if (!d) return;
    struct dirent* e;
    int pinned = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.') continue;
        char commPath[64];
        snprintf(commPath, sizeof commPath, "/proc/self/task/%s/comm", e->d_name);
        FILE* f = fopen(commPath, "r");
        if (!f) continue;
        char name[64] = {0};
        if (fgets(name, sizeof name, f)) {
            size_t len = strlen(name);
            if (len && name[len - 1] == '\n') name[len - 1] = '\0';
        }
        fclose(f);
        if (strcmp(name, "Link Main") == 0 || strcmp(name, "Link Dispatcher") == 0) {
            pid_t tid = (pid_t)atoi(e->d_name);
            cpu_set_t set;
            CPU_ZERO(&set);
            CPU_SET(controlCore, &set);
            if (sched_setaffinity(tid, sizeof set, &set) == 0) {
                fprintf(stderr, "[link] pinned %s (tid %d) to control core %d\n", name, (int)tid, controlCore);
                pinned++;
            } else {
                fprintf(stderr, "[link] warning: failed to pin %s (tid %d) to core %d\n", name, (int)tid, controlCore);
            }
        }
    }
    closedir(d);
    if (!pinned) fprintf(stderr, "[link] warning: no Link Main/Dispatcher threads found to pin yet (may not have spawned)\n");
}

aloop::DisplayConfig g_displayCfg;

aloop::AudioConfig loadConfig(const char* path) {
    aloop::AudioConfig cfg;
    FILE* f = fopen(path, "r");
    if (!f) { fprintf(stderr, "[aloop] no config at %s — using defaults\n", path); return cfg; }
    aloop::RemoteTokenChoice tokenChoice;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        int v; float sv; char s[200];
        if (aloop::parseDisplayConfigLine(line, g_displayCfg)) continue;
        if (aloop::parseBleMidiConfigLine(line, aloop::bleMidiConfig())) continue;
        if (aloop::RemoteTokenChoice::parseLine(line, tokenChoice)) { aloop::remoteToken().choose(tokenChoice); continue; }
        if (sscanf(line, " home_fx = %d", &v) == 1) cfg.homeFxCore = v;
        else if (sscanf(line, " user_fx = %d", &v) == 1) cfg.userFxCore = v;
        else if (sscanf(line, " audio_priority = %d", &v) == 1) cfg.rtPriority = v;
        else if (sscanf(line, " block_size = %d", &v) == 1) cfg.blockSize = v;
        else if (sscanf(line, " sample_rate = %d", &v) == 1) cfg.sampleRate = v;
        else if (sscanf(line, " channels = %d", &v) == 1) cfg.channels = v;
        else if (sscanf(line, " stereo_out = %d", &v) == 1) cfg.stereoOut = (v != 0);
        else if (sscanf(line, " user_dir = %199s", s) == 1) cfg.userDir = s;
        else if (sscanf(line, " disable_core3_lv2 = %d", &v) == 1) cfg.disableCore3Lv2 = (v != 0);
        else if (sscanf(line, " diag_extfreq_trace = %d", &v) == 1) cfg.diagExtFreqTrace = (v != 0);
        else if (sscanf(line, " midi_device = %199s", s) == 1) cfg.midiDevice = s;
        else if (sscanf(line, " audio_device = %199s", s) == 1) cfg.audioDevice = s;
        else if (sscanf(line, " instrument_device = %199s", s) == 1) cfg.instrumentDevice = s;
        else if (sscanf(line, " latency_trim_samples = %d", &v) == 1) cfg.latencyTrimSamples = v;
        else if (sscanf(line, " instrument_device_match = %199[^\n\r]", s) == 1) cfg.instrumentDeviceMatch = aloop::cleanMatchValue(s);
        else if (sscanf(line, " ko2_device_match = %199[^\n\r]", s) == 1) cfg.ko2DeviceMatch = aloop::cleanMatchValue(s);
        else if (sscanf(line, " ko2_period_frames = %d", &v) == 1) cfg.ko2PeriodFrames = v;
        else if (sscanf(line, " instrument_periods = %d", &v) == 1) cfg.instrumentPeriods = v;
        else if (sscanf(line, " hardware_watchdog = %199s", s) == 1) cfg.hardwareWatchdog = s;
        else if (sscanf(line, " midi_clock = %d", &v) == 1) cfg.midiClockOut = (v != 0);
        else if (sscanf(line, " midi_clock_lead_us = %d", &v) == 1) g_midiClockLeadMicros = v;
        else if (sscanf(line, " enabled = %199s", s) == 1) {
            cfg.linkEnabled = (strcmp(s, "true") == 0 || strcmp(s, "1") == 0 ||
                               strcmp(s, "yes") == 0  || strcmp(s, "on") == 0);
        }
        else if (sscanf(line, " share_grid = %d", &v) == 1) cfg.shareGrid = (v != 0);
        else if (sscanf(line, " iface = %199s", s) == 1) cfg.linkIface = s;
        else if (sscanf(line, " iface_wait_sec = %d", &v) == 1) cfg.linkIfaceWaitSec = v;
        else if (sscanf(line, " usb_record = %199s", s) == 1) {
            cfg.usbRecordEnabled = (strcmp(s, "true") == 0 || strcmp(s, "1") == 0 ||
                                     strcmp(s, "yes") == 0  || strcmp(s, "on") == 0);
        }
        else if (sscanf(line, " usb_mount_point = %199s", s) == 1) cfg.usbMountPoint = s;
        else if (sscanf(line, " input1_mode = %15s", s) == 1) aloop::inputRecordableDefaults()[0] = strcmp(s, "passthrough") != 0;
        else if (sscanf(line, " input2_mode = %15s", s) == 1) aloop::inputRecordableDefaults()[1] = strcmp(s, "passthrough") != 0;
        else if (sscanf(line, " usb_chunk_minutes = %d", &v) == 1) cfg.usbChunkMinutes = v;
        else if (sscanf(line, " usb_chunk_count = %d", &v) == 1) cfg.usbChunkCount = v;
        else if (sscanf(line, " pool_mb = %d", &v) == 1) cfg.poolMb = v;
        else if (sscanf(line, " synth_voices = %d", &v) == 1) cfg.synthVoices = v;
        else if (sscanf(line, " synth_space = %f", &sv) == 1) cfg.synthSpace = sv;
        else if (sscanf(line, " synth_core = %d", &v) == 1) cfg.synthCore = v;
        else if (sscanf(line, " synth_arena_mb = %d", &v) == 1) cfg.synthArenaMb = v;
        else if (sscanf(line, " duplex_restart = %d", &v) == 1) cfg.duplexRestart = v != 0;
        else if (sscanf(line, " debug_tap_seconds = %d", &v) == 1) cfg.debugTapSeconds = v;
        else if (sscanf(line, " playback_refill = %d", &v) == 1) cfg.playbackRefill = v != 0;
        else if (sscanf(line, " playback_gate_frames = %d", &v) == 1) cfg.playbackGateFrames = v;
        else if (sscanf(line, " round_trip_frames = %d", &v) == 1) cfg.roundTripFrames = v;
        else if (sscanf(line, " playback_gate_ceiling_frames = %d", &v) == 1) cfg.playbackGateCeilingFrames = v;
    }
    fclose(f);
    return cfg;
}
}

int main(int argc, char** argv) {
    aloop::bootMark("process start");
    const char* configPath = "/etc/aloop.conf";
    for (int i = 1; i < argc - 1; i++)
        if (!strcmp(argv[i], "--config")) configPath = argv[i + 1];

    const aloop::StopSignals stopSignals(onSignal);
    signal(SIGUSR2, onTapSignal);

    aloop::AudioConfig cfg = loadConfig(configPath);
    if (cfg.synthSpace >= 0.0f) aloop::SurgeSynth::setDefaultDial(0, 7, cfg.synthSpace);
    aloop::rejectCardIndexConfig(cfg.instrumentDevice, "instrument_device", "",
                                 "the card is chosen by instrument_device_match and the KO2 rule", stderr);
    aloop::rejectCardIndexConfig(cfg.audioDevice, "audio_device", "hw:UAC2Gadget,0",
                                 "the gadget must stay a named card so it is excluded from the instrument choice", stderr);
    aloop::ko2DeviceMatchConfig() = cfg.ko2DeviceMatch;
    aloop::audioDeviceConfig() = cfg.audioDevice;
    aloop::instrumentNamesConfig() = { cfg.instrumentDevice, cfg.instrumentDeviceMatch };
    {
        const int cores = aloop::configuredCpuCount();
        const CoreLayout layout = defaultCoreLayout(cores);
        if (cfg.homeFxCore < 0 || cfg.homeFxCore >= cores) cfg.homeFxCore = layout.home;
        if (cfg.userFxCore < 0 || cfg.userFxCore >= cores) cfg.userFxCore = layout.user;
        g_controlCore = layout.control;
        printf("[aloop] %d CPU core(s): audio on core %d, user FX on core %d, Link and control on core %d\n",
               cores, cfg.homeFxCore, cfg.userFxCore, g_controlCore);
    }
    printf("[aloop] %d Hz, %d-sample block, home-FX core %d, user-FX core %d, rtprio %d\n",
           cfg.sampleRate, cfg.blockSize, cfg.homeFxCore, cfg.userFxCore, cfg.rtPriority);

    cfg.memoryLocked = mlockall(MCL_CURRENT | MCL_FUTURE) == 0;
    if (!cfg.memoryLocked)
        fprintf(stderr, "[aloop] warning: mlockall failed (need CAP_IPC_LOCK / rtprio limits)\n");

    aloop::HardwareWatchdog watchdog;
    if (!cfg.hardwareWatchdog.empty()) watchdog.start(cfg.hardwareWatchdog.c_str());

    aloop::LinkBridge link;
    aloop::AudioThread audio;

    aloop::ParamStore params;
    aloop::bindControlParams(params);
    aloop::bindInputLevels(params);
    if (!audio.start(cfg, &params, &link)) {
        fprintf(stderr, "[aloop] fatal: could not start audio pipeline\n");
        return 1;
    }
    link.start((double)cfg.sampleRate, cfg.linkEnabled);
    pinLinkThreadsToControlCore(g_controlCore);

    aloop::GridShare gridShare;
    if (cfg.shareGrid && cfg.linkEnabled) {
        if (gridShare.open()) printf("[link] sharing the loop grid on udp/%u\n", (unsigned)aloop::kGridNoticePort);
        else fprintf(stderr, "[link] udp/%u did not open: the loop grid is not shared\n", (unsigned)aloop::kGridNoticePort);
    }
    int masterLenSlot = -1, gridBeatsSlot = -1;
    const auto tellGrid = [&] {
        if (gridShare.fd() < 0) return;
        if (masterLenSlot < 0) masterLenSlot = params.getSlot("cmd/master_len");
        if (gridBeatsSlot < 0) gridBeatsSlot = params.getSlot("cmd/recorded_beats");
        const float beats = params.getBySlot(gridBeatsSlot, 0.0f);
        const bool holding = params.getBySlot(masterLenSlot, 0.0f) > 0.0f && beats >= 1.0f;
        gridShare.tell(holding, link.audioRead().bpm, (double)beats, aloop::peerGridNowMicros());
    };

    std::atomic<bool> midiSaidGoodbye{false};
    bool rebootAsked = false;
    std::thread midiThread([&, dev = cfg.midiDevice, prio = cfg.rtPriority]{ aloop::raiseMidiInputPriority(prio); aloop::runMidiLoop(params, dev.c_str(), &audio, &link, g_run); midiSaidGoodbye.store(true, std::memory_order_release); });

    aloop::Telemetry telem;
    telem.start(4445, &audio);

    aloop::RemoteControl remote;
    if (aloop::remoteToken().off()) fprintf(stderr, "[remote] the token is switched off ([remote] token = is empty in aloop.conf): the reboot and log listener stays closed\n");
    else remote.start(4446, [] { return aloop::remoteToken().current(); }, [&rebootAsked] { rebootAsked = true; g_run.store(false); });

    aloop::MidiClock midiClock;
    midiClock.setLeadMicros(g_midiClockLeadMicros);
    if (cfg.midiClockOut) {
        midiClock.start(clockWiringFor(link), cfg.rtPriority);
        link.wakeOnANewGrid(midiClock.wakeFd());
    }

    aloop::PortalHook portal;
    portal.inputLevelsAre([&params](int input) { return params.get(aloop::kInputLevelParams[input], aloop::kInputLevelAtUnity); },
                          [&params](int input, float dial) { params.setByName(aloop::kInputLevelParams[input], dial); });
    portal.start(&audio, &link, cfg.sampleRate, [&midiClock](int64_t leadMicros) { midiClock.setLeadMicros(leadMicros); });

    aloop::Displays displays;
    g_displayCfg.core = g_controlCore;
    displays.start(g_displayCfg, &audio);

    printf("[aloop] ready.\n");
    aloop::bootMark("control ready");
    bool firstAudioReported = false;
    uint64_t ticksSinceRouteFollow = 0;
    uint64_t ticksSinceNetworkPoll = kTicksPerNetworkPoll;
    int64_t secondsSinceStart = 0;
    aloop::LinkMembership membership(cfg.linkIfaceWaitSec);
    int recordedBeatsSlot = -1;

    aloop::ControlLoop control(kControlTickMicros);
    control.onTick([&](uint64_t ticks) {
        if (!firstAudioReported && aloop::firstAudioBlockNs().load(std::memory_order_relaxed) != 0) {
            firstAudioReported = true;
            aloop::bootMark("first audio block", aloop::firstAudioBlockNs().load());
        }
        if (recordedBeatsSlot < 0) recordedBeatsSlot = params.getSlot("cmd/recorded_beats");
        const float beatsForPhaseQuantum = params.getBySlot(recordedBeatsSlot, 0.0f);
        const aloop::PeerGrid peer = gridShare.current(aloop::peerGridNowMicros());
        const double idleQuantum = peer.beats >= 1.0 ? peer.beats : aloop::kLinkQuantum;
        link.setLoopPhaseQuantumBeats(beatsForPhaseQuantum >= 1.0f ? (double)beatsForPhaseQuantum : idleQuantum);
        ticksSinceNetworkPoll += ticks;
        if (cfg.linkEnabled && ticksSinceNetworkPoll >= kTicksPerNetworkPoll) {
            secondsSinceStart += (int64_t)(ticksSinceNetworkPoll * kControlTickMicros / 1000000);
            ticksSinceNetworkPoll = 0;
            link.joinNetwork(membership.poll(aloop::reachableNetworks(cfg.linkIface.c_str()), secondsSinceStart));
        }
        link.controlTick();
        tellGrid();
        watchdog.controlTick();
        telem.refreshStatusFile();
        if (g_tapDumpRequested.exchange(false))
            fprintf(stderr, "[tap] %s %s\n", kDebugTapPath, aloop::AudioThread::dumpDebugTap(kDebugTapPath) ? "written" : "not written");
        ticksSinceRouteFollow += ticks;
        if (ticksSinceRouteFollow >= kTicksPerRouteFollow || audio.instrumentLost()) {
            ticksSinceRouteFollow = 0;
            audio.followInstrumentRoute();
        }
    });
    control.onReadable(stopSignals.fd(), [&stopSignals] {
        stopSignals.takeIn();
        g_run.store(false);
    });
    control.onReadable(telem.queryFd(), [&telem] { telem.answerQueries(); });
    control.onReadable(remote.fd(), [&remote] { remote.poll(); });
    control.onReadable(portal.fd(), [&portal] { portal.serve(); });
    control.onReadable(link.wakeFd(), [&link, &midiClock, &tellGrid] {
        link.applyPending();
        midiClock.timelineMoved();
        tellGrid();
    });
    if (gridShare.fd() >= 0)
        control.onReadable(gridShare.fd(), [&] {
            const int64_t now = aloop::peerGridNowMicros();
            if (!gridShare.receive(now)) return;
            const aloop::PeerGrid peer = gridShare.current(now);
            if (gridBeatsSlot < 0) gridBeatsSlot = params.getSlot("cmd/recorded_beats");
            if (peer.beats < 1.0 || params.getBySlot(gridBeatsSlot, 0.0f) >= 1.0f) return;
            link.setLoopPhaseQuantumBeats(peer.beats);
            link.republish();
        });
    control.runWhile(g_run);
    midiClock.stop();
    aloop::remoteMidiQueue().push(nullptr, 0);
    if (rebootAsked) rebootOnceSaidGoodbye(midiSaidGoodbye);

    printf("[aloop] shutting down.\n");
    watchdog.stopCleanly();
    midiThread.join();
    displays.stop();
    audio.stop();
    telem.stop();
    portal.stop();
    remote.stop();
    link.stop();
    return 0;
}
