#include "telemetry.h"
#include "build_identity.h"
#include "json_number.h"
#include "midi.h"
#include "midi_clock.h"
#include "receiver_transport.h"
#include "../dsp/audio_thread.h"

#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/inotify.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <atomic>
#include <cerrno>
#include <charconv>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <ctime>
#include <string>
#include <system_error>

namespace aloop {

namespace {
int g_sock = -1;
int g_port = 4445;

std::string g_runDir = "/run/aloop";
constexpr const char* kStatusName = "status.json";
constexpr const char* kWifiRoleName = "wifi_role";
constexpr int64_t kStatusFileEveryMs = 1000;
constexpr int kQueriesPerWake = 16;

std::string g_buildId;
std::string g_buildCommit;

void identifyBuild() {
    g_buildId = buildIdOfThisBinary();
    char path[4096];
    const ssize_t n = readlink("/proc/self/exe", path, sizeof path);
    std::string record;
    if (n > 0 && (size_t)n < sizeof path) {
        if (FILE* f = std::fopen((std::string(path, (size_t)n) + ".build").c_str(), "rb")) {
            char text[4096];
            record.assign(text, std::fread(text, 1, sizeof text, f));
            std::fclose(f);
        }
    }
    g_buildCommit = commitOfBuild(record, g_buildId);
    printf("[aloop] build %s commit %s\n", g_buildId.empty() ? "unknown" : g_buildId.c_str(), g_buildCommit.empty() ? "unknown" : g_buildCommit.c_str());
}

std::string runDirFile(const char* name) { return g_runDir + "/" + name; }
constexpr uint32_t kRunDirEvents = IN_CLOSE_WRITE | IN_MOVED_TO | IN_MOVED_FROM | IN_CREATE | IN_DELETE | IN_DELETE_SELF | IN_MOVE_SELF;
constexpr uint32_t kRunDirGone = IN_Q_OVERFLOW | IN_IGNORED | IN_DELETE_SELF | IN_MOVE_SELF;
constexpr uint32_t kStatusReplaced = IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO;

int g_runDirWatch = -1;
char g_wifiRole[8] = "sta";
FILE* g_statusFile = nullptr;

int64_t monoMs() {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

std::atomic<int>      g_padIndex{-1};
std::atomic<int>      g_padFlash{0};
std::atomic<int>      g_padBackground{0};
std::atomic<int64_t>  g_padLateUs{0};
std::atomic<int64_t>  g_padBpmMilli{0};
std::atomic<int64_t>  g_padAtMonoMs{0};
std::atomic<uint64_t> g_padSeq{0};

void ensureStatusDirExists() {
    if (mkdir(g_runDir.c_str(), 0755) != 0 && errno != EEXIST)
        fprintf(stderr, "[telem] warning: could not create %s (%s)\n", g_runDir.c_str(), strerror(errno));
}

constexpr const char* kInstrumentShapeNames[] = { "duplex", "split", "playback", "capture" };

class DecimalArena {
public:
    const char* fixed(double value, int places) {
        char* const first = text_ + used_;
        if (!appendFixed(value, places)) return "";
        return terminate(first);
    }

    template <size_t N>
    const char* fixedList(const float (&values)[N], int places) {
        char* const first = text_ + used_;
        if (!appendChar('[')) return "";
        for (size_t i = 0; i < N; i++) {
            if (i && !appendChar(',')) return "";
            if (!appendFixed(values[i], places)) return "";
        }
        if (!appendChar(']')) return "";
        return terminate(first);
    }

    bool overflowed() const { return overflowed_; }

private:
    bool appendFixed(double value, int places) {
        if (overflowed_) return false;
        const std::to_chars_result r = std::to_chars(text_ + used_, text_ + sizeof text_, value, std::chars_format::fixed, places);
        if (r.ec != std::errc()) { overflowed_ = true; return false; }
        used_ = (size_t)(r.ptr - text_);
        return true;
    }

    bool appendChar(char c) {
        if (overflowed_ || used_ >= sizeof text_) { overflowed_ = true; return false; }
        text_[used_++] = c;
        return true;
    }

    const char* terminate(const char* first) {
        if (!appendChar('\0')) return "";
        return first;
    }

    char text_[16384];
    size_t used_ = 0;
    bool overflowed_ = false;
};

void readWifiRole() {
    char role[sizeof g_wifiRole] = "sta";
    FILE* rf = fopen(runDirFile(kWifiRoleName).c_str(), "r");
    if (rf) {
        size_t rn = fread(role, 1, sizeof role - 1, rf);
        role[rn] = 0;
        fclose(rf);
        if (rn == 0) { role[0] = 's'; role[1] = 't'; role[2] = 'a'; role[3] = 0; }
    }
    memcpy(g_wifiRole, role, sizeof role);
}

void watchRunDir() {
    g_runDirWatch = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (g_runDirWatch >= 0 && inotify_add_watch(g_runDirWatch, g_runDir.c_str(), kRunDirEvents) < 0) {
        close(g_runDirWatch);
        g_runDirWatch = -1;
    }
    if (g_runDirWatch < 0) fprintf(stderr, "[telem] cannot watch /run/aloop, reading wifi_role on every publish\n");
}

void closeStatusFile() {
    if (g_statusFile) fclose(g_statusFile);
    g_statusFile = nullptr;
}

void followRunDir() {
    if (g_runDirWatch < 0) { readWifiRole(); return; }
    bool roleChanged = false, statusReplaced = false, watchLost = false;
    alignas(struct inotify_event) char events[4096];
    for (;;) {
        const ssize_t got = read(g_runDirWatch, events, sizeof events);
        if (got <= 0) break;
        for (ssize_t at = 0; at + (ssize_t)sizeof(struct inotify_event) <= got;) {
            const struct inotify_event* e = (const struct inotify_event*)(events + at);
            if (e->mask & kRunDirGone) watchLost = true;
            else if (e->len && !strcmp(e->name, kWifiRoleName)) roleChanged = true;
            else if (e->len && (e->mask & kStatusReplaced) && !strcmp(e->name, kStatusName)) statusReplaced = true;
            at += (ssize_t)(sizeof(struct inotify_event) + e->len);
        }
    }
    if (watchLost) {
        close(g_runDirWatch);
        g_runDirWatch = -1;
        fprintf(stderr, "[telem] lost the /run/aloop watch, reading wifi_role on every publish\n");
    }
    if (roleChanged || watchLost) readWifiRole();
    if (statusReplaced || watchLost) closeStatusFile();
}

void writeStatusFile(const char* json, size_t len) {
    if (!g_statusFile) {
        g_statusFile = fopen(runDirFile(kStatusName).c_str(), "a");
        if (!g_statusFile) return;
        setvbuf(g_statusFile, nullptr, _IONBF, 0);
    }
    if (ftruncate(fileno(g_statusFile), 0) == 0) fwrite(json, 1, len, g_statusFile);
    if (g_runDirWatch < 0) closeStatusFile();
}
}

void publishBeatPadMark(int index, int64_t lateMicros, double bpm, int flash, int background) {
    g_padIndex.store(index, std::memory_order_relaxed);
    g_padFlash.store(flash, std::memory_order_relaxed);
    g_padBackground.store(background, std::memory_order_relaxed);
    g_padLateUs.store(lateMicros, std::memory_order_relaxed);
    g_padBpmMilli.store((int64_t)(bpm * 1000.0), std::memory_order_relaxed);
    g_padAtMonoMs.store(monoMs(), std::memory_order_release);
    g_padSeq.fetch_add(1, std::memory_order_release);
}

BeatPadMark beatPadMark() {
    BeatPadMark m;
    m.seq        = g_padSeq.load(std::memory_order_acquire);
    m.index      = g_padIndex.load(std::memory_order_relaxed);
    m.flash      = g_padFlash.load(std::memory_order_relaxed);
    m.background = g_padBackground.load(std::memory_order_relaxed);
    m.lateMicros = g_padLateUs.load(std::memory_order_relaxed);
    m.bpm        = (double)g_padBpmMilli.load(std::memory_order_relaxed) / 1000.0;
    const int64_t at = g_padAtMonoMs.load(std::memory_order_acquire);
    m.ageMs      = at ? monoMs() - at : -1;
    return m;
}

void Telemetry::start(int udpPort, const AudioThread* audio, const std::string& runDir) {
    g_port = udpPort;
    audio_ = audio;
    g_runDir = runDir;
    identifyBuild();
    ensureStatusDirExists();
    watchRunDir();
    readWifiRole();
    g_sock = socket(AF_INET, SOCK_DGRAM, 0);
    if (g_sock < 0) { fprintf(stderr, "[telem] socket failed\n"); return; }
    int flags = fcntl(g_sock, F_GETFL, 0);
    fcntl(g_sock, F_SETFL, flags | O_NONBLOCK);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    a.sin_port = htons((uint16_t)g_port);
    if (bind(g_sock, (sockaddr*)&a, sizeof a) < 0)
        fprintf(stderr, "[telem] bind :%d failed\n", g_port);
    else
        fprintf(stderr, "[telem] listening on udp/%d (query for status)\n", g_port);
}

void Telemetry::stop() {
    if (g_sock >= 0) { close(g_sock); g_sock = -1; }
    if (g_runDirWatch >= 0) { close(g_runDirWatch); g_runDirWatch = -1; }
    closeStatusFile();
}

int Telemetry::queryFd() const { return g_sock; }

void Telemetry::answerQueries() {
    if (g_sock < 0) return;
    char json[12288];
    size_t jsonLen = 0;
    for (int i = 0; i < kQueriesPerWake; i++) {
        char req[64]; sockaddr_in from{}; socklen_t fl = sizeof from;
        const ssize_t r = recvfrom(g_sock, req, sizeof req - 1, 0, (sockaddr*)&from, &fl);
        if (r < 0) break;
        if (r == 0) continue;
        if (jsonLen == 0) jsonLen = buildStatus(json, sizeof json);
        if (jsonLen) sendto(g_sock, json, jsonLen, 0, (sockaddr*)&from, fl);
    }
}

void Telemetry::refreshStatusFile() {
    const int64_t now = monoMs();
    if (lastStatusFileMs_ >= 0 && now - lastStatusFileMs_ < kStatusFileEveryMs) return;
    lastStatusFileMs_ = now;
    char json[12288];
    const size_t jsonLen = buildStatus(json, sizeof json);
    if (jsonLen) writeStatusFile(json, jsonLen);
}

size_t Telemetry::buildStatus(char* json, size_t jsonCapacity) const {
    AudioThread::Telemetry t{};
    if (audio_) t = audio_->snapshotTelemetry();
    const BeatPadMark padMark = beatPadMark();
    const MidiStats ms = midiStats();
    const MidiClockStats mc = midiClockStats();

    uint32_t recBits = 0, playBits = 0, contentBits = 0;
    for (int i = 0; i < AudioThread::Telemetry::kLoopers; i++) {
        if (t.looperRec[i])  recBits  |= (1u << i);
        if (t.looperPlay[i]) playBits |= (1u << i);
        if (t.looperHasContent[i]) contentBits |= (1u << i);
    }

    followRunDir();

    char bluetooth[448];
    writeBleStatusField(bleMidiStatus(), bluetooth, sizeof bluetooth);

    DecimalArena decimals;
    char unsanitized[12288];
    int n = snprintf(unsanitized, sizeof unsanitized,
        "{\"build\":{\"id\":\"%s\",\"commit\":\"%s\"},\"core_busy\":[%s,%s,%s,%s],\"xruns\":%llu,"
        "\"xruns_capture\":%llu,\"xruns_playback\":%llu,\"xruns_playback_follow\":%llu,\"skipped_frames\":%llu,"
        "\"stalls\":{\"readi\":%llu,\"writei\":%llu},"
        "\"instrument_shape\":\"%s\",\"instrument_capture\":\"%s\",\"instrument_playback\":\"%s\","
        "\"audio_device\":{\"linked_start\":%s,\"stall_reopens\":%llu,\"reopen_failures\":%llu,\"reprimes\":%llu,\"output_latency_us\":%s,\"mirror_backing_off\":%s,\"mirror_host_listening\":%s,\"mirror_lost_blocks\":%llu},"
        "\"knee\":{\"played_samples\":%llu,\"master_above_knee\":%llu,\"master_would_clip\":%llu,\"cue_would_clip\":%llu,\"record_would_clip\":%llu},"
        "\"preset_store\":{\"ok\":%llu,\"fail\":%llu,\"last_us\":%llu,\"max_block_us\":%llu},"
        "\"sampler_states\":{\"filled\":%u,\"switches\":%u,\"max_us\":%u,\"dropped_events\":%u,\"voice_steals\":%u,\"voice_cuts\":%u,\"refused_notes\":%u},"
        "\"performance_save\":{\"state\":\"%s\",\"permille\":%d,\"attempts\":%u},"
        "\"link\":{\"synced\":%s,\"bpm\":%s,\"peers\":%d,\"playing\":%s,\"phase_err_beats\":%s},"
        "\"wifi\":\"%s\",\"monitor_mode\":%s,"
        "\"glitch_engaged\":%s,"
        "\"usb_recording\":%s,\"usb_rec_overruns\":%llu,"
        "\"pool\":{\"chunks\":%u,\"free\":%u,\"exhausted\":%llu,\"locked\":%s,\"active_loopers\":%d,\"whole_sample_renders\":%llu,\"loop_journals\":%llu,\"loops_returned\":%d,\"frames_away\":%lld},"
        "\"audio_peak\":{\"in\":%s,\"out\":%s,\"master\":%s},"
        "\"stage_peak\":{\"fin\":%s,\"fin_fx\":%s,\"dry_gate\":%s,\"pre\":%s,\"post\":%s},"
        "\"flags\":{\"keys_multimode\":%s},"
        "\"eff_speed\":%s,"
        "\"alsa_roundtrip_samples\":%s,\"servo_roundtrip_samples\":%s,\"playback_gate_samples\":%s,\"latency_bias_samples\":%s,\"latency_trim_samples\":%s,"
        "\"round_trip_hold\":{\"target_samples\":%s,\"silent_gaps\":%llu,\"gap_frames\":%s,\"dropped_frames\":%llu,"
        "\"last_gap\":{\"audio_samples\":%llu,\"seconds_after_start\":%d,\"delay_before\":%s,\"lowest_queue\":%d,\"longest_interval_us\":%d,\"work_in_it_us\":%d},"
        "\"late_blocks\":{\"over_us\":[%d,%d,%d,%d,%d,%d],\"count\":[%u,%u,%u,%u,%u,%u],\"lowest_queue_of_the_minute\":%d,\"last_seconds_after_start\":%d,\"last_us\":%d}},"
        "\"longest_block\":{\"us\":%u,\"cpu_us\":%u,\"at_sample\":%llu,\"late_us\":%u,\"minute_us\":%u,\"minute_cpu_us\":%u,\"minute_at_sample\":%llu,\"minute_late_us\":%u,\"over\":%llu,\"blocks\":%llu},"
        "\"resample_fold\":{\"sum\":%s,\"samples\":%llu},"
        "\"resample_chain\":{\"sum\":%s,\"samples\":%llu},"
        "\"sustain_cmd\":%s,\"sustain_gate\":%s,"
        "\"input_recordable\":[%s,%s],\"input_levels\":[%s,%s],\"input_peaks\":[%s,%s],\"fx_bank\":%s,\"quant_all_beats\":%s,\"granulator\":%s,"
        "\"midi\":{\"events\":%llu,\"injected\":%llu,\"max_input_us\":%u,\"max_led_us\":%u,\"led_deferred\":%llu},%s"
        "\"midi_clock\":{\"outputs\":%d,\"ticks\":%llu,\"restarts\":%llu,\"port_full\":%llu,\"max_late_us\":%u,\"start_late_us\":%lld,\"plays\":%s},"
        "\"synth\":{\"ready\":%s,\"engaged\":%s,\"threaded\":%s,\"voices\":%d,\"voice_cap\":%d,\"load\":%s,\"peak\":%s,\"shed\":%u,\"late\":%u,\"blocks_ahead\":%d,\"least_spare_us\":%s,\"notes_held_back\":%u,\"arena_fallbacks\":%llu,\"inline\":%s,\"probe_p999_us\":%s,\"graph_p999_us\":%s,\"inline_fallbacks\":%llu},"
        "\"play\":{\"mode\":%d,\"notes\":%d,\"points\":%d,\"beat\":%s,\"stopped\":%s,\"onsets\":%u,\"dropped\":%u,\"skips\":%u,\"stacked\":%u,\"worst_late_samples\":%s},"
        "\"grid_beat_index\":%d,\"master_phase_beats\":%s,\"master_len_samples\":%s,\"recorded_beats\":%s,"
        "\"beat_mark\":{\"valid\":%s,\"beat\":%s,\"index\":%d,\"ms_to_next\":%s,\"late_ms\":%s},"
        "\"beat_pad_mark\":{\"seq\":%llu,\"index\":%d,\"flash\":%d,\"background\":%d,\"late_ms\":%s,\"age_ms\":%lld,\"bpm\":%s},"
        "\"groove\":{\"shuffle\":%d,\"beat_len_samples\":%s,\"swing_offset_samples\":%s,\"swing_grid_beats\":%s},"
        "\"loopers\":{\"rec\":%u,\"play\":%u,\"content\":%u,\"vol\":%s,\"level\":%s,\"wraplen\":%s,\"readpos\":%s,\"writeidx\":%s,\"stateflags\":%s,\"latencybias\":%s},\"sample_clock\":{\"audio_samples\":%llu,\"last_take_arm_sample\":%llu,\"last_take_span_samples\":%s,\"write_idx_us\":%s,\"arm_lead_samples\":%d,\"arm_leads_clamped\":%llu,\"arms_held_back\":%llu,\"master_phase_samples\":%s,\"link_target_samples\":%s,\"link_capture_us\":%s,\"link_now_us\":%s,\"link_loop_phase_beats\":%s,\"create_audio_samples\":%s,\"create_span_samples\":%s,\"create_master_len\":%s,\"create_phase_samples\":%s,\"impose_audio_samples\":%s,\"impose_target_samples\":%s}}",
        g_buildId.c_str(), g_buildCommit.c_str(),
        decimals.fixed(t.coreBusyPct[0], 0), decimals.fixed(t.coreBusyPct[1], 0), decimals.fixed(t.coreBusyPct[2], 0), decimals.fixed(t.coreBusyPct[3], 0),
        (unsigned long long)t.xruns,
        (unsigned long long)t.xrunsCapture,
        (unsigned long long)t.xrunsPlayback,
        (unsigned long long)t.xrunsPlaybackFollow,
        (unsigned long long)t.skippedFrames,
        (unsigned long long)t.stallReadi,
        (unsigned long long)t.stallWritei,
        kInstrumentShapeNames[t.instrumentShape >= 0 && t.instrumentShape < 4 ? t.instrumentShape : 0], t.instrumentCapture, t.instrumentPlayback,
        t.streamsLinked ? "true" : "false", (unsigned long long)t.stallReopens, (unsigned long long)t.reopenFailures, (unsigned long long)t.reprimes,
        decimals.fixed(t.outputLatencyUs, 0), t.mirrorBackingOff ? "true" : "false", t.mirrorHostListening ? "true" : "false", (unsigned long long)t.mirrorLostBlocks,
        (unsigned long long)t.playedSamples, (unsigned long long)t.masterAboveKneeSamples, (unsigned long long)t.masterWouldClipSamples, (unsigned long long)t.cueWouldClipSamples, (unsigned long long)t.recordWouldClipSamples,
        (unsigned long long)t.presetStores,
        (unsigned long long)t.presetStoreFailures,
        (unsigned long long)t.presetStoreLastUs,
        (unsigned long long)t.presetStoreMaxBlockUs,
        t.samplerStatesFilled, t.samplerStateSwitches, t.samplerStateMaxUs, (unsigned)t.samplerDroppedEvents, (unsigned)t.samplerVoiceSteals, (unsigned)t.samplerVoiceCuts, (unsigned)t.samplerRefusedNotes,
        saveStateName(t.save.state), t.save.permille, t.save.attempts,
        t.linkSynced ? "true" : "false", decimals.fixed(t.bpm, 1),
        t.linkPeers, t.linkPlaying ? "true" : "false",
        decimals.fixed(t.linkPhaseErrBeats, 3),
        g_wifiRole,
        t.monitorMode ? "true" : "false",
        t.glitchEngaged ? "true" : "false",
        t.usbRecording ? "true" : "false", (unsigned long long)t.usbRecOverruns,
        (unsigned)t.poolChunks, (unsigned)t.poolFreeChunks, (unsigned long long)t.poolExhausted,
        t.poolLocked ? "true" : "false", t.loopActiveLoopers, (unsigned long long)t.loopWholeSampleRenders,
        (unsigned long long)t.loopJournals, __builtin_popcount(t.loopsReturned), (long long)t.framesAway,
        decimals.fixed(t.inPeak, 4), decimals.fixed(t.outPeak, 4), decimals.fixed(t.masterPeak, 4),
        decimals.fixed(t.stageFin, 4), decimals.fixed(t.stageFinFx, 4), decimals.fixed(t.stageDryGate, 4), decimals.fixed(t.stagePre, 4), decimals.fixed(t.stagePost, 4),
        decimals.fixed(t.keysMultimode, 0), decimals.fixed(t.effSpeed, 4),
        decimals.fixed(t.alsaRoundTripSamples, 1), decimals.fixed(t.servoRoundTripSamples, 1), decimals.fixed(t.playbackGateSamples, 1), decimals.fixed(t.latencyBiasSamples, 1), decimals.fixed(t.latencyTrimSamples, 1),
        decimals.fixed(t.roundTripTargetSamples, 1), (unsigned long long)t.silentGaps, decimals.fixed(t.silentGapFrames, 1), (unsigned long long)t.roundTripDroppedFrames,
        (unsigned long long)t.lastGap.atSample, t.lastGap.secondsAfterStart, decimals.fixed(t.lastGap.delayBefore, 1), t.lastGap.lowestQueueFrames, t.lastGap.longestIntervalUs, t.lastGap.workInItUs,
        aloop::LateBlocks::kUpToMicros[0], aloop::LateBlocks::kUpToMicros[1], aloop::LateBlocks::kUpToMicros[2], aloop::LateBlocks::kUpToMicros[3], aloop::LateBlocks::kUpToMicros[4], aloop::LateBlocks::kUpToMicros[5],
        t.lateBlocks.longerThan[0], t.lateBlocks.longerThan[1], t.lateBlocks.longerThan[2], t.lateBlocks.longerThan[3], t.lateBlocks.longerThan[4], t.lateBlocks.longerThan[5],
        t.lateBlocks.lowestQueueOfTheMinute, t.lateBlocks.lastSeconds, t.lateBlocks.lastMicros,
        t.longestBlocks.sinceStart.workMicros, t.longestBlocks.sinceStart.cpuMicros, (unsigned long long)t.longestBlocks.sinceStart.frame, t.longestBlocks.latestStartMicros,
        t.longestBlocks.lastMinute.workMicros, t.longestBlocks.lastMinute.cpuMicros, (unsigned long long)t.longestBlocks.lastMinute.frame, t.longestBlocks.latestStartLastMinute,
        (unsigned long long)t.longestBlocks.ranOver, (unsigned long long)t.longestBlocks.blocks,
        decimals.fixed(t.resampleFoldSum, 1), (unsigned long long)t.resampleFoldSamples,
        decimals.fixed(t.resampleChainSum, 1), (unsigned long long)t.resampleChainSamples,
        decimals.fixed(t.sustainCmd, 2), decimals.fixed(t.sustainGate, 2),
        decimals.fixed(t.inputRecordable[0], 0), decimals.fixed(t.inputRecordable[1], 0), decimals.fixed(t.inputLevel[0], 3), decimals.fixed(t.inputLevel[1], 3), decimals.fixed(t.inputPeak[0], 4), decimals.fixed(t.inputPeak[1], 4), decimals.fixed(t.fxBank, 0), decimals.fixed(t.quantAllBeats, 0), t.granulatorOn ? "true" : "false",
        (unsigned long long)ms.events, (unsigned long long)ms.injected, (unsigned)ms.maxInputUs, (unsigned)ms.maxLedUs, (unsigned long long)ms.ledDeferred, bluetooth,
        mc.outputs, (unsigned long long)mc.ticks, (unsigned long long)mc.restarts, (unsigned long long)mc.portFull, (unsigned)mc.maxLateUs, (long long)mc.startLateUs, clockReceiversRun() ? "true" : "false",
        t.synthReady ? "true" : "false", t.synthEngaged ? "true" : "false", t.synthThreaded ? "true" : "false",
        t.synthVoices, t.synthVoiceCap, decimals.fixed(t.synthLoad, 3), decimals.fixed(t.synthPeak, 4), (unsigned)t.synthShed, (unsigned)t.synthLate, t.synthDepth, decimals.fixed(t.synthLeastSpareUs, 1), (unsigned)t.synthHeldBack,
        (unsigned long long)t.synthArenaFallbacks,
        t.synthInline ? "true" : "false", decimals.fixed(t.synthProbeP999Us, 1), decimals.fixed(t.synthGraphP999Us, 1), (unsigned long long)t.synthInlineFallbacks,
        t.playMode, t.patternNotes, t.patternPoints, decimals.fixed(t.patternBeat, 5), t.patternStopped ? "true" : "false",
        (unsigned)t.patternOnsets, (unsigned)t.patternDropped, (unsigned)t.patternSkips, (unsigned)t.patternStacked, decimals.fixed(t.patternWorstLateSamples, 3),
        t.gridBeatIndex, decimals.fixed(t.masterPhaseBeats, 5),
        decimals.fixed(t.masterLenSamples, 1), decimals.fixed(t.recordedBeats, 3),
        t.beatMarkValid ? "true" : "false", decimals.fixed(t.beatMarkBeat, 5), t.beatMarkIndex,
        decimals.fixed(t.beatMarkMsToNext, 1), decimals.fixed(t.beatMarkLateMs, 3),
        (unsigned long long)padMark.seq, padMark.index, padMark.flash, padMark.background,
        decimals.fixed((double)padMark.lateMicros / 1000.0, 3), (long long)padMark.ageMs, decimals.fixed(padMark.bpm, 3),
        t.shuffleMode, decimals.fixed(t.grooveBeatLenSamples, 1),
        decimals.fixed(t.grooveSwingOffsetSamples, 1), decimals.fixed(t.grooveSwingGridBeats, 3),
        recBits, playBits, contentBits, decimals.fixedList(t.looperVol, 2), decimals.fixedList(t.looperLevel, 4), decimals.fixedList(t.looperWrapLen, 0), decimals.fixedList(t.looperReadPos, 0), decimals.fixedList(t.looperWriteIdx, 0), decimals.fixedList(t.looperStateFlags, 0), decimals.fixedList(t.looperLatencyBias, 1),
        (unsigned long long)t.audioSampleCount, (unsigned long long)t.lastTakeArmSample,
        decimals.fixed(t.lastTakeSpanSamples, 1), decimals.fixed(t.writeIdxMicros, 0), (int)t.armLeadSamples, (unsigned long long)t.armLeadsClamped, (unsigned long long)t.armsHeldBack, decimals.fixed(t.masterPhaseSamples, 1),
        decimals.fixed(t.linkTargetSamples, 1), decimals.fixed(t.linkCaptureUs, 0), decimals.fixed(t.linkNowUs, 0), decimals.fixed(t.linkLoopPhaseBeats, 4),
        decimals.fixed(t.createAudioSamples, 1), decimals.fixed(t.createSpanSamples, 1), decimals.fixed(t.createMasterLen, 1), decimals.fixed(t.createPhaseSamples, 1),
        decimals.fixed(t.imposeAudioSamples, 1), decimals.fixed(t.imposeTargetSamples, 1));
    if (decimals.overflowed() || n < 0 || (size_t)n >= sizeof unsanitized) return 0;
    return aloop::sanitizeJsonNonFinite(unsanitized, (size_t)n, json, jsonCapacity);
}

}
