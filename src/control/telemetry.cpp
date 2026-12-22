#include "telemetry.h"
#include "json_number.h"
#include "midi.h"
#include "midi_clock.h"
#include "../dsp/audio_thread.h"

#include <sys/socket.h>
#include <sys/stat.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <fcntl.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <cstdint>
#include <ctime>

namespace aloop {

namespace {
int g_sock = -1;
int g_port = 4445;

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
    if (mkdir("/run/aloop", 0755) != 0 && errno != EEXIST)
        fprintf(stderr, "[telem] warning: could not create /run/aloop (%s)\n", strerror(errno));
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

void Telemetry::start(int udpPort, const AudioThread* audio) {
    g_port = udpPort;
    audio_ = audio;
    ensureStatusDirExists();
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

void Telemetry::stop() { if (g_sock >= 0) { close(g_sock); g_sock = -1; } }

void Telemetry::publish() {
    if (g_sock < 0) return;

    AudioThread::Telemetry t{};
    if (audio_) t = audio_->snapshotTelemetry();
    const BeatPadMark padMark = beatPadMark();
    const MidiStats ms = midiStats();
    const MidiClockStats mc = midiClockStats();

    uint32_t recBits = 0, playBits = 0;
    char vols[20 * 5 + 2]; int vp = 0; vols[vp++] = '[';
    char levels[20 * 7 + 2]; int lvp = 0; levels[lvp++] = '[';
    char wraplens[20 * 9 + 2]; int wlp = 0; wraplens[wlp++] = '[';
    char readposes[20 * 9 + 2]; int rpp = 0; readposes[rpp++] = '[';
    char writeidxs[20 * 9 + 2]; int wip = 0; writeidxs[wip++] = '[';
    char stateflags[20 * 6 + 2]; int sfp = 0; stateflags[sfp++] = '[';
    char biases[20 * 9 + 2]; int bp = 0; biases[bp++] = '[';
    for (int i = 0; i < AudioThread::Telemetry::kLoopers; i++) {
        if (t.looperRec[i])  recBits  |= (1u << i);
        if (t.looperPlay[i]) playBits |= (1u << i);
        vp += snprintf(vols + vp, sizeof vols - vp, i ? ",%.2f" : "%.2f", t.looperVol[i]);
        lvp += snprintf(levels + lvp, sizeof levels - lvp, i ? ",%.4f" : "%.4f", t.looperLevel[i]);
        wlp += snprintf(wraplens + wlp, sizeof wraplens - wlp, i ? ",%.0f" : "%.0f", t.looperWrapLen[i]);
        rpp += snprintf(readposes + rpp, sizeof readposes - rpp, i ? ",%.0f" : "%.0f", t.looperReadPos[i]);
        wip += snprintf(writeidxs + wip, sizeof writeidxs - wip, i ? ",%.0f" : "%.0f", t.looperWriteIdx[i]);
        sfp += snprintf(stateflags + sfp, sizeof stateflags - sfp, i ? ",%.0f" : "%.0f", t.looperStateFlags[i]);
        bp += snprintf(biases + bp, sizeof biases - bp, i ? ",%.1f" : "%.1f", t.looperLatencyBias[i]);
    }
    vols[vp++] = ']'; vols[vp] = 0;
    levels[lvp++] = ']'; levels[lvp] = 0;
    wraplens[wlp++] = ']'; wraplens[wlp] = 0;
    readposes[rpp++] = ']'; readposes[rpp] = 0;
    writeidxs[wip++] = ']'; writeidxs[wip] = 0;
    stateflags[sfp++] = ']'; stateflags[sfp] = 0;
    biases[bp++] = ']'; biases[bp] = 0;

    char wifiRole[8] = "sta";
    FILE* rf = fopen("/run/aloop/wifi_role", "r");
    if (rf) {
        size_t rn = fread(wifiRole, 1, sizeof wifiRole - 1, rf);
        wifiRole[rn] = 0;
        fclose(rf);
        if (rn == 0) { wifiRole[0] = 's'; wifiRole[1] = 't'; wifiRole[2] = 'a'; wifiRole[3] = 0; }
    }

    char json[8192];
    int n = snprintf(json, sizeof json,
        "{\"core_busy\":[%.0f,%.0f,%.0f,%.0f],\"xruns\":%llu,"
        "\"xruns_capture\":%llu,\"xruns_playback\":%llu,\"xruns_playback_follow\":%llu,\"skipped_frames\":%llu,"
        "\"stalls\":{\"readi\":%llu,\"writei\":%llu},"
        "\"preset_store\":{\"ok\":%llu,\"fail\":%llu,\"last_us\":%llu,\"max_block_us\":%llu},"
        "\"link\":{\"synced\":%s,\"bpm\":%.1f,\"peers\":%d,\"playing\":%s,\"phase_err_beats\":%.3f},"
        "\"wifi\":\"%s\",\"monitor_mode\":%s,"
        "\"glitch_engaged\":%s,"
        "\"usb_recording\":%s,\"usb_rec_overruns\":%llu,"
        "\"pool\":{\"chunks\":%u,\"free\":%u,\"exhausted\":%llu,\"locked\":%s,\"active_loopers\":%d},"
        "\"audio_peak\":{\"in\":%.4f,\"out\":%.4f,\"master\":%.4f},"
        "\"stage_peak\":{\"fin\":%.4f,\"fin_fx\":%.4f,\"dry_gate\":%.4f,\"pre\":%.4f,\"post\":%.4f},"
        "\"flags\":{\"keys_multimode\":%.0f},"
        "\"eff_speed\":%.4f,"
        "\"alsa_roundtrip_samples\":%.1f,\"servo_roundtrip_samples\":%.1f,\"playback_gate_samples\":%.1f,\"latency_bias_samples\":%.1f,\"latency_trim_samples\":%.1f,"
        "\"resample_fold\":{\"sum\":%.1f,\"samples\":%llu},"
        "\"resample_chain\":{\"sum\":%.1f,\"samples\":%llu},"
        "\"sustain_cmd\":%.2f,\"sustain_gate\":%.2f,"
        "\"input_recordable\":[%.0f,%.0f],\"fx_bank\":%.0f,\"quant_all_beats\":%.0f,\"granulator\":%s,"
        "\"midi\":{\"events\":%llu,\"max_input_us\":%u,\"max_led_us\":%u,\"led_deferred\":%llu},"
        "\"midi_clock\":{\"outputs\":%d,\"ticks\":%llu,\"restarts\":%llu,\"port_full\":%llu,\"max_late_us\":%u},"
        "\"synth\":{\"ready\":%s,\"engaged\":%s,\"threaded\":%s,\"voices\":%d,\"voice_cap\":%d,\"load\":%.3f,\"peak\":%.4f,\"shed\":%u,\"late\":%u,\"arena_fallbacks\":%llu},"
        "\"grid_beat_index\":%d,\"master_phase_beats\":%.5f,\"master_len_samples\":%.1f,\"recorded_beats\":%.3f,"
        "\"beat_mark\":{\"valid\":%s,\"beat\":%.5f,\"index\":%d,\"ms_to_next\":%.1f,\"late_ms\":%.3f},"
        "\"beat_pad_mark\":{\"seq\":%llu,\"index\":%d,\"flash\":%d,\"background\":%d,\"late_ms\":%.3f,\"age_ms\":%lld,\"bpm\":%.3f},"
        "\"groove\":{\"shuffle\":%d,\"gate\":%d,\"beat_len_samples\":%.1f,\"gate_min\":%.3f,\"gate_max\":%.3f,\"swing_offset_samples\":%.1f,\"swing_grid_beats\":%.3f},"
        "\"loopers\":{\"rec\":%u,\"play\":%u,\"vol\":%s,\"level\":%s,\"wraplen\":%s,\"readpos\":%s,\"writeidx\":%s,\"stateflags\":%s,\"latencybias\":%s},\"sample_clock\":{\"audio_samples\":%llu,\"last_take_arm_sample\":%llu,\"last_take_span_samples\":%.1f,\"master_phase_samples\":%.1f,\"link_target_samples\":%.1f,\"link_capture_us\":%.0f,\"link_now_us\":%.0f,\"link_loop_phase_beats\":%.4f,\"create_audio_samples\":%.1f,\"create_span_samples\":%.1f,\"create_master_len\":%.1f,\"create_phase_samples\":%.1f,\"impose_audio_samples\":%.1f,\"impose_target_samples\":%.1f}}",
        t.coreBusyPct[0], t.coreBusyPct[1], t.coreBusyPct[2], t.coreBusyPct[3],
        (unsigned long long)t.xruns,
        (unsigned long long)t.xrunsCapture,
        (unsigned long long)t.xrunsPlayback,
        (unsigned long long)t.xrunsPlaybackFollow,
        (unsigned long long)t.skippedFrames,
        (unsigned long long)t.stallReadi,
        (unsigned long long)t.stallWritei,
        (unsigned long long)t.presetStores,
        (unsigned long long)t.presetStoreFailures,
        (unsigned long long)t.presetStoreLastUs,
        (unsigned long long)t.presetStoreMaxBlockUs,
        t.linkSynced ? "true" : "false", t.bpm,
        t.linkPeers, t.linkPlaying ? "true" : "false",
        t.linkPhaseErrBeats,
        wifiRole,
        t.monitorMode ? "true" : "false",
        t.glitchEngaged ? "true" : "false",
        t.usbRecording ? "true" : "false", (unsigned long long)t.usbRecOverruns,
        (unsigned)t.poolChunks, (unsigned)t.poolFreeChunks, (unsigned long long)t.poolExhausted,
        t.poolLocked ? "true" : "false", t.loopActiveLoopers,
        t.inPeak, t.outPeak, t.masterPeak,
        t.stageFin, t.stageFinFx, t.stageDryGate, t.stagePre, t.stagePost,
        t.keysMultimode, t.effSpeed,
        t.alsaRoundTripSamples, t.servoRoundTripSamples, t.playbackGateSamples, t.latencyBiasSamples, t.latencyTrimSamples,
        t.resampleFoldSum, (unsigned long long)t.resampleFoldSamples,
        t.resampleChainSum, (unsigned long long)t.resampleChainSamples,
        t.sustainCmd, t.sustainGate,
        t.inputRecordable[0], t.inputRecordable[1], t.fxBank, t.quantAllBeats, t.granulatorOn ? "true" : "false",
        (unsigned long long)ms.events, (unsigned)ms.maxInputUs, (unsigned)ms.maxLedUs, (unsigned long long)ms.ledDeferred,
        mc.outputs, (unsigned long long)mc.ticks, (unsigned long long)mc.restarts, (unsigned long long)mc.portFull, (unsigned)mc.maxLateUs,
        t.synthReady ? "true" : "false", t.synthEngaged ? "true" : "false", t.synthThreaded ? "true" : "false",
        t.synthVoices, t.synthVoiceCap, t.synthLoad, t.synthPeak, (unsigned)t.synthShed, (unsigned)t.synthLate,
        (unsigned long long)t.synthArenaFallbacks,
        t.gridBeatIndex, t.masterPhaseBeats,
        t.masterLenSamples, t.recordedBeats,
        t.beatMarkValid ? "true" : "false", t.beatMarkBeat, t.beatMarkIndex,
        t.beatMarkMsToNext, t.beatMarkLateMs,
        (unsigned long long)padMark.seq, padMark.index, padMark.flash, padMark.background,
        (double)padMark.lateMicros / 1000.0, (long long)padMark.ageMs, padMark.bpm,
        t.shuffleMode, t.gateMode, t.grooveBeatLenSamples, t.grooveGateMin, t.grooveGateMax,
        t.grooveSwingOffsetSamples, t.grooveSwingGridBeats,
        recBits, playBits, vols, levels, wraplens, readposes, writeidxs, stateflags, biases,
        (unsigned long long)t.audioSampleCount, (unsigned long long)t.lastTakeArmSample,
        t.lastTakeSpanSamples, t.masterPhaseSamples,
        t.linkTargetSamples, t.linkCaptureUs, t.linkNowUs, t.linkLoopPhaseBeats,
        t.createAudioSamples, t.createSpanSamples, t.createMasterLen, t.createPhaseSamples,
        t.imposeAudioSamples, t.imposeTargetSamples);
    if (n < 0 || (size_t)n >= sizeof json) return;

    char safe[sizeof json + 64];
    const size_t safeN = aloop::sanitizeJsonNonFinite(json, (size_t)n, safe, sizeof safe);
    if (safeN == 0 || safeN >= sizeof json) return;
    memcpy(json, safe, safeN + 1);
    n = (int)safeN;

    FILE* statusFile = fopen("/run/aloop/status.json", "w");
    if (statusFile) { fwrite(json, 1, (size_t)n, statusFile); fclose(statusFile); }

    char req[64]; sockaddr_in from{}; socklen_t fl = sizeof from;
    ssize_t r = recvfrom(g_sock, req, sizeof req - 1, 0, (sockaddr*)&from, &fl);
    if (r > 0) {
        req[r] = 0;
        sendto(g_sock, json, (size_t)n, 0, (sockaddr*)&from, fl);
    }
}

}
