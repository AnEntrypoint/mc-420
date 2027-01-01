#include "audio_thread.h"
#include "../host/lv2_host.h"
#include "../control/midi.h"
#include "../control/apc_grid.h"
#include "../link/link_bridge.h"
#include "sampler/sampler.h"
#include "sample_pool.h"
#include "boot_marks.h"
#include "grid_birth.h"
#include "lost_grid.h"
#include "loop_engine.h"
#include "looper_desk.h"
#include "loop_journal.h"
#include "arm_lead.h"
#include "usb_host_state.h"
#include "pitch_lock_guard.h"
#include "alsa_device_select.h"
#include "instrument_route.h"
#include "capture_route.h"
#include "input_level.h"
#include "output_mix.h"
#include "live_volume.h"
#include "swing_phase.h"
#include "duplex_servo.h"
#include "round_trip_hold.h"
#include "playback_pacing.h"
#include "../control/hardware_watchdog.h"
#include "seam_correction.h"
#include "usb_irq.h"
#include "pcm_format.h"
#include "surge_synth.h"
#include "coded_kits.h"
#include "sequencer_voices.h"
#include "cpu_class.h"
#include "debug_tap.h"
#include "lost_time.h"
#include "flight_heard.h"
#include "block_flight.h"
#include "remembered_math.h"
#include "shown_state.h"
#include "rt_arena.h"
#include "snacPeriodTracker.h"
#include "block_clock.h"
#include "audio_setup.h"
#include "post_stage.h"
#include "build_station.h"
#include "cloud_station.h"
#include "mix_controls.h"
#include "pitch_dial.h"
#include "pre_stage.h"
#include "source_cut.h"
#include "from_the_top.h"
#include "../control/receiver_transport.h"
#include "../storage/usb_recorder.h"
#include "../storage/performance_store.h"

#include <pthread.h>
#include <sched.h>
#include <ctime>
#include <cstdio>
#include <cstring>
#include <cerrno>
#include <atomic>
#include <vector>
#include <thread>
#include <unistd.h>
#include <memory>
#include <algorithm>
#include <cmath>
#include <cstdint>
#if defined(__SSE2__) && !defined(__aarch64__)
#include <xmmintrin.h>
#include <pmmintrin.h>
#endif

#if __has_include(<alsa/asoundlib.h>)
#include <alsa/asoundlib.h>
#define ALOOP_HAVE_ALSA 1
#endif

#include <fstream>
#include <sstream>
#include <string>


#include <map>
#include <string>
struct FaustUI {
    std::map<std::string, float*> zones;
    std::vector<std::string> path;
    std::string full(const char* label) const {
        std::string p;
        for (auto& g : path) if (!g.empty()) { p += g; p += "/"; }
        p += label;
        return p;
    }
    void openTabBox(const char* l){ path.push_back(l?l:""); }
    void openHorizontalBox(const char* l){ path.push_back(l?l:""); }
    void openVerticalBox(const char* l){ path.push_back(l?l:""); }
    void closeBox(){ if(!path.empty()) path.pop_back(); }
    void addButton(const char* l, float* z){ zones[full(l)]=z; }
    void addCheckButton(const char* l, float* z){ zones[full(l)]=z; }
    void addVerticalSlider(const char* l, float* z, float, float, float, float){ zones[full(l)]=z; }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float){ zones[full(l)]=z; }
    void addNumEntry(const char* l, float* z, float, float, float, float){ zones[full(l)]=z; }
    void addHorizontalBargraph(const char* l, float* z, float, float){ zones[full(l)]=z; }
    void addVerticalBargraph(const char* l, float* z, float, float){ zones[full(l)]=z; }
    void addSoundfile(const char*, const char*, void**){}
    void declare(float*, const char*, const char*){}
    float* cellNamed(const std::string& name) const {
        const auto exact = zones.find(name);
        if (exact != zones.end()) return exact->second;
        for (const auto& kv : zones)
            if (kv.first.size() >= name.size() && kv.first.compare(kv.first.size() - name.size(), name.size(), name) == 0) return kv.second;
        return nullptr;
    }
    void set(const char* name, float v){
        auto it=zones.find(name);
        if(it!=zones.end()){ *it->second=v; return; }
        std::string suf(name);
        for(auto& kv:zones){ const std::string& k=kv.first;
            if(k.size()>=suf.size() && k.compare(k.size()-suf.size(), suf.size(), suf)==0){ *kv.second=v; return; } }
    }
    float get(const char* name, float def=0.0f) const {
        auto it=zones.find(name);
        if(it!=zones.end()) return *it->second;
        std::string suf(name);
        for(auto& kv:zones){ const std::string& k=kv.first;
            if(k.size()>=suf.size() && k.compare(k.size()-suf.size(), suf.size(), suf)==0) return *kv.second; }
        return def;
    }
};

namespace aloop {

namespace {
std::atomic<bool> g_running{false};
std::atomic<bool> g_workerExited{false};
pthread_t g_worker;
AudioThread::Telemetry g_telem{};
std::atomic<uint32_t> g_telemSeq{0};
constexpr size_t kTelemetryWords = (sizeof(AudioThread::Telemetry) + sizeof(uint64_t) - 1) / sizeof(uint64_t);
std::atomic<uint64_t> g_telemPublished[kTelemetryWords]{};
std::atomic<int> g_activeSampleRate{48000};

void publishTelemetry() {
    static uint64_t staged[kTelemetryWords] = {};
    std::memcpy(staged, &g_telem, sizeof g_telem);
    const uint32_t seq = g_telemSeq.load(std::memory_order_relaxed);
    g_telemSeq.store(seq + 1, std::memory_order_relaxed);
    std::atomic_thread_fence(std::memory_order_release);
    for (size_t w = 0; w < kTelemetryWords; w++) g_telemPublished[w].store(staged[w], std::memory_order_relaxed);
    g_telemSeq.store(seq + 2, std::memory_order_release);
    g_shownState.publish(g_telem, g_activeSampleRate.load(std::memory_order_relaxed));
}
std::atomic<int> g_liveLatencyTrimSamples{0};
DebugTap g_debugTap;
AudioConfig g_cfg;
ParamStore* g_params = nullptr;
LinkBridge* g_link = nullptr;
aloop::Sampler* g_sampler = nullptr;
std::atomic<aloop::Lv2Host*> g_homeFx{nullptr};
aloop::UsbRecorder* g_usbRecorder = nullptr;
std::atomic<aloop::PerformanceStore*> g_performanceStore{nullptr};
std::unique_ptr<aloop::CodedKitPlayer> g_codedPlayerOwner;
std::unique_ptr<aloop::CodedKitRenderer> g_codedRendererOwner;
std::unique_ptr<aloop::Sampler> g_samplerOwner;
std::unique_ptr<aloop::SequencerVoices> g_sequencerOwner;
std::unique_ptr<aloop::SurgeSynth> g_synthOwner;
std::atomic<aloop::SurgeSynth*> g_synth{nullptr};
std::unique_ptr<aloop::Lv2Host> g_homeFxOwner;
std::unique_ptr<aloop::Lv2Host> g_userFxOwner;
std::unique_ptr<aloop::DubSpace> g_dubSpaceOwner;
std::unique_ptr<aloop::DrumStrip> g_drumStripOwner;
std::unique_ptr<aloop::LoopSpace> g_drumSpaceOwner;
std::unique_ptr<aloop::Swirl> g_swirlOwner;
std::unique_ptr<aloop::MixPunch> g_mixPunchOwner;
std::unique_ptr<aloop::BuildStation> g_buildStationOwner;
std::unique_ptr<aloop::CloudStation> g_cloudStationOwner;
std::atomic<bool> g_fxLoaded{false};
std::unique_ptr<aloop::UsbRecorder> g_usbRecorderOwner;
std::unique_ptr<aloop::PerformanceStore> g_performanceStoreOwner;

double g_resampleFoldSum = 0.0;
uint64_t g_resampleFoldSamples = 0;
double g_prevBlockFoldSum = 0.0;
double g_resampleChainSum = 0.0;
uint64_t g_resampleChainSamples = 0;
double g_prevBlockChainLatency = 0.0;

constexpr size_t kWorkerStackBytes = 1024u * 1024u;
constexpr int kPitchStageLatencySamples = aloop::PreStage::kPitchStageLatencySamples;
constexpr int kPitchShiftLatencySamples = 128;
constexpr float kPitchShiftSemisFloor = 0.01f;
constexpr int kMicrorepeatBlockSamples = 64;
constexpr float kReferenceBlockSeconds = 64.0f / 48000.0f;
constexpr float kFoldRampSeconds = 16.0f * kReferenceBlockSeconds;
constexpr float kLoopDirectPolePerReferenceBlock = 0.9355f;

float g_manualSpeedMul = 1.0f;

static std::string targetToZone(const std::string& target) {
    if (target.rfind("looper", 0) == 0) {
        auto slash = target.find('/');
        if (slash != std::string::npos) {
            int idx = atoi(target.c_str() + 6);
            char z[64];
            snprintf(z, sizeof z, "looper%2d/%s", idx, target.c_str() + slash + 1);
            return z;
        }
    }
    if (target == "fx/hp")      return "HPCUT";
    if (target == "fx/lp")      return "LPCUT";
    if (target == "fx/lpres")   return "LPRES";
    if (target == "fx/lpslope") return "LPSLOPE";
    if (target == "fx/reverb")  return "REVAMT";
    if (target == "fx/delay")   return "DELAYAMT";
    if (target == "fx/time")    return "TIME";
    if (target == "fx/formant") return "FORMANT";
    if (target == "fx/pitch")   return "SEMIS";
    if (target == "fx/bank")    return "fx/bank";
    if (target.rfind("fx/dubgate/", 0) == 0) return target;
    if (target.rfind("fx/dublfo/", 0) == 0) return target;
    if (target.rfind("fx/keys/", 0) == 0) return target;
    return "";
}

bool setRealtimeSelf(int core, int prio) {
    cpu_set_t set;
    CPU_ZERO(&set);
    CPU_SET(core, &set);
    if (pthread_setaffinity_np(pthread_self(), sizeof(set), &set) != 0)
        fprintf(stderr, "[audio] warning: could not pin to core %d\n", core);
    sched_param sp{};
    sp.sched_priority = prio;
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) {
        fprintf(stderr, "[audio] warning: SCHED_FIFO prio %d failed (need rtprio limit)\n", prio);
        return false;
    }
    return true;
}
}

static void setFlushToZero() {
#if defined(__aarch64__)
    uint64_t fpcr;
    __asm__ volatile("mrs %0, fpcr" : "=r"(fpcr));
    fpcr |= (1ULL << 24);
    __asm__ volatile("msr fpcr, %0" :: "r"(fpcr));
#elif defined(__SSE2__)
    _MM_SET_FLUSH_ZERO_MODE(_MM_FLUSH_ZERO_ON);
    _MM_SET_DENORMALS_ZERO_MODE(_MM_DENORMALS_ZERO_ON);
#endif
}

struct GrooveSwing { double gridBeats; double ratio; };

static constexpr GrooveSwing kGrooveSwings[5] = {
    { 0.5,  0.50 },
    { 0.5,  0.54 },
    { 0.5,  0.58 },
    { 0.25, 0.58 },
    { 0.25, 0.66 },
};

static constexpr double kGrooveSwingMaxSeconds = 0.040;


static bool diagRateAllow(timespec& lastTs, bool& haveLast, double minIntervalS = 1.0) {
    timespec nowTs; clock_gettime(CLOCK_MONOTONIC, &nowTs);
    if (!haveLast) { lastTs = nowTs; haveLast = true; return true; }
    double dt = (double)(nowTs.tv_sec - lastTs.tv_sec) + (double)(nowTs.tv_nsec - lastTs.tv_nsec) / 1e9;
    if (dt < minIntervalS) return false;
    lastTs = nowTs;
    return true;
}

static constexpr double kDiagGapMinIntervalS = 10.0;

static bool diagGapAllow() {
    static timespec lastTs{};
    static bool haveLast = false;
    return diagRateAllow(lastTs, haveLast, kDiagGapMinIntervalS);
}

#ifdef ALOOP_HAVE_ALSA
struct InstrumentPcm {
    snd_pcm_t* cap = nullptr;
    snd_pcm_t* play = nullptr;
    aloop::PcmFormat capFmt = aloop::PcmFormat::S32;
    aloop::PcmFormat playFmt = aloop::PcmFormat::S32;
    int capCh = 0;
    int playCh = 0;
    unsigned rate = 0;
    int periods = 2;
    int periodFrames = 0;
    std::string dev;
    std::string capDev;
    std::string playDev;
    std::string cardId;
    bool ko2 = false;
};

enum class InstrumentShape { Duplex = 0, Split = 1, PlaybackOnly = 2, CaptureOnly = 3 };

static InstrumentShape shapeOf(const InstrumentPcm& in) {
    if (!in.cap) return InstrumentShape::PlaybackOnly;
    if (!in.play) return InstrumentShape::CaptureOnly;
    return aloop::cardIdOfDevice(in.capDev) == aloop::cardIdOfDevice(in.playDev) ? InstrumentShape::Duplex : InstrumentShape::Split;
}

static bool directionAbsent(int err) {
    return err == -ENOENT || err == -ENODEV || err == -ENXIO;
}
static InstrumentPcm g_instrument;

static bool configureInstrumentPcm(snd_pcm_t* pcm, unsigned rate, int wantCh, int period, int periods,
                                   aloop::PcmFormat& fmtOut, int& chOut, int& periodOut) {
    static const snd_pcm_format_t kAlsa[] = { SND_PCM_FORMAT_S32_LE, SND_PCM_FORMAT_S24_LE, SND_PCM_FORMAT_FLOAT_LE,
                                              SND_PCM_FORMAT_S24_3LE, SND_PCM_FORMAT_S16_LE };
    static const aloop::PcmFormat kOurs[] = { aloop::PcmFormat::S32, aloop::PcmFormat::S24In32, aloop::PcmFormat::Float32,
                                              aloop::PcmFormat::S24Packed, aloop::PcmFormat::S16 };
    const char* dir = snd_pcm_stream(pcm) == SND_PCM_STREAM_CAPTURE ? "capture" : "playback";
    auto refused = [&](const char* step, int err) {
        fprintf(stderr, "[audio] %s %s at %u Hz, %d x %d frames: %s refused: %s\n",
                snd_pcm_name(pcm), dir, rate, periods, period, step, snd_strerror(err));
        return false;
    };
    snd_pcm_hw_params_t* hw;
    snd_pcm_hw_params_alloca(&hw);
    int err = snd_pcm_hw_params_any(pcm, hw);
    if (err < 0) return refused("hw_params_any", err);
    if ((err = snd_pcm_hw_params_set_access(pcm, hw, SND_PCM_ACCESS_RW_INTERLEAVED)) < 0) return refused("interleaved access", err);
    int fi = -1;
    for (int i = 0; i < 5 && fi < 0; i++) if (snd_pcm_hw_params_test_format(pcm, hw, kAlsa[i]) == 0) fi = i;
    if (fi < 0) return refused("every sample format", -EINVAL);
    if ((err = snd_pcm_hw_params_set_format(pcm, hw, kAlsa[fi])) < 0) return refused(snd_pcm_format_name(kAlsa[fi]), err);
    unsigned chMin = 0, chMax = 0;
    snd_pcm_hw_params_get_channels_min(hw, &chMin);
    snd_pcm_hw_params_get_channels_max(hw, &chMax);
    unsigned ch = (unsigned)wantCh;
    if (chMin > 0 && ch < chMin) ch = chMin;
    if (chMax > 0 && ch > chMax) ch = chMax;
    if ((err = snd_pcm_hw_params_set_channels(pcm, hw, ch)) < 0) return refused("channel count", err);
    if ((err = snd_pcm_hw_params_set_rate(pcm, hw, rate, 0)) < 0) return refused("sample rate", err);
    snd_pcm_uframes_t periodFrames = (snd_pcm_uframes_t)period;
    if ((err = snd_pcm_hw_params_set_period_size_near(pcm, hw, &periodFrames, nullptr)) < 0) return refused("period size", err);
    snd_pcm_uframes_t bufSize = periodFrames * (snd_pcm_uframes_t)periods;
    if ((err = snd_pcm_hw_params_set_buffer_size_near(pcm, hw, &bufSize)) < 0) return refused("buffer size", err);
    if ((err = snd_pcm_hw_params(pcm, hw)) < 0) return refused("hw_params", err);
    if (periodFrames != (snd_pcm_uframes_t)period)
        fprintf(stderr, "[audio] warning: device would not grant period=%d frames, got %lu — latency will not match block_size\n",
                period, (unsigned long)periodFrames);
    snd_pcm_sw_params_t* sw;
    snd_pcm_sw_params_alloca(&sw);
    snd_pcm_sw_params_current(pcm, sw);
    snd_pcm_sw_params_set_start_threshold(pcm, sw, (snd_pcm_uframes_t)g_cfg.blockSize);
    snd_pcm_sw_params_set_avail_min(pcm, sw, periodFrames);
    snd_pcm_sw_params_set_tstamp_mode(pcm, sw, SND_PCM_TSTAMP_ENABLE);
    snd_pcm_sw_params_set_tstamp_type(pcm, sw, SND_PCM_TSTAMP_TYPE_MONOTONIC);
    if (snd_pcm_sw_params(pcm, sw) < 0)
        fprintf(stderr, "[audio] warning: sw_params (start_threshold) rejected — playback may not auto-start\n");
    fprintf(stderr, "[audio] %s %s: %u ch %s (device range %u-%u ch), period %lu, buffer %lu frames\n",
            snd_pcm_name(pcm), dir, ch, snd_pcm_format_name(kAlsa[fi]), chMin, chMax,
            (unsigned long)periodFrames, (unsigned long)bufSize);
    fmtOut = kOurs[fi];
    chOut = (int)ch;
    periodOut = (int)periodFrames;
    return true;
}

static bool configureInstrumentPair(InstrumentPcm& in, unsigned rate, int capWant, int playWant, int period) {
    const int firstPeriods = g_cfg.instrumentPeriods >= 2 ? g_cfg.instrumentPeriods : aloop::instrumentFirstPeriods(in.ko2, g_cfg.ko2PeriodFrames, in.dev);
    for (int periods = firstPeriods; periods <= std::max(firstPeriods, 4); periods++) {
        if (in.cap && !configureInstrumentPcm(in.cap, rate, capWant, period, periods, in.capFmt, in.capCh, in.periodFrames)) continue;
        if (in.play && !configureInstrumentPcm(in.play, rate, playWant, period, periods, in.playFmt, in.playCh, in.periodFrames)) continue;
        in.periods = periods;
        in.rate = rate;
        return true;
    }
    return false;
}

static bool configureInstrument(InstrumentPcm& in, int period, int capWant, int playWant) {
    unsigned rates[3] = { (unsigned)g_cfg.sampleRate, 48000u, 44100u };
    for (int r = 0; r < 3; r++) {
        if (r > 0 && rates[r] == rates[0]) continue;
        if (configureInstrumentPair(in, rates[r], capWant, playWant, period)) return true;
    }
    const bool capHw = !in.cap || in.capDev.rfind("hw:", 0) == 0;
    const bool playHw = !in.play || in.playDev.rfind("hw:", 0) == 0;
    if (!capHw || !playHw) return false;
    const std::string plugCapDev = in.cap ? "plug" + in.capDev : std::string();
    const std::string plugPlayDev = in.play ? "plug" + in.playDev : std::string();
    snd_pcm_t* plugCap = nullptr;
    snd_pcm_t* plugPlay = nullptr;
    if ((in.cap && snd_pcm_open(&plugCap, plugCapDev.c_str(), SND_PCM_STREAM_CAPTURE, 0) != 0) ||
        (in.play && snd_pcm_open(&plugPlay, plugPlayDev.c_str(), SND_PCM_STREAM_PLAYBACK, 0) != 0)) {
        if (plugCap) snd_pcm_close(plugCap);
        if (plugPlay) snd_pcm_close(plugPlay);
        return false;
    }
    if (in.cap) snd_pcm_close(in.cap);
    if (in.play) snd_pcm_close(in.play);
    in.cap = plugCap;
    in.play = plugPlay;
    if (!configureInstrumentPair(in, (unsigned)g_cfg.sampleRate, capWant, playWant, period)) return false;
    fprintf(stderr, "[audio] %s runs neither %d nor 44100 Hz natively -- using plug devices, ALSA resamples\n",
            in.dev.c_str(), g_cfg.sampleRate);
    if (in.cap) in.capDev = plugCapDev;
    if (in.play) in.playDev = plugPlayDev;
    in.dev = in.play ? in.playDev : in.capDev;
    return true;
}

static aloop::InstrumentRoute<InstrumentPcm> g_instrumentRoute{nullptr};

static std::atomic<bool> g_inAlsaWait{false};
static std::atomic<bool> g_droppingStalledStreams{false};
static std::atomic<bool> g_reopenRequested{false};
static std::atomic<bool> g_bootQuiet{false};
static std::atomic<bool> g_usbMirrorWanted{true};
static std::atomic<uint64_t> g_streamsStartedAtLoop{0};
static constexpr int kStallReopenMs = 250;
static constexpr int kStreamStartStallMs = 1500;
static constexpr int kUsbHostCheckMs = 1000;
static constexpr int kStallWatchStepMs = 50;
static constexpr int kBootDoneCheckMs = 1000;
static constexpr const char* kBootDonePath = "/run/aloop/boot-done";
static constexpr float kReprimeQuietPeak = 3.1622777e-5f;
static constexpr double kReprimeQuietSeconds = 0.5;
static constexpr double kDacShareOfLatencyTrim = 0.5;
static constexpr int kPlaybackRoomWaitMs = 100;
static constexpr int kLongestRestoreWaitBlocks = 64;

static void watchAudioStalls() {
    uint64_t lastCount = audioLoopCount().load(std::memory_order_relaxed);
    int stuckMs = 0;
    int bootCheckMs = 0;
    int usbHostCheckMs = kUsbHostCheckMs;
    while (g_running.load()) {
        struct timespec step{0, (long)kStallWatchStepMs * 1000000L};
        nanosleep(&step, nullptr);
        if ((usbHostCheckMs += kStallWatchStepMs) >= kUsbHostCheckMs) {
            usbHostCheckMs = 0;
            g_usbMirrorWanted.store(aloop::usbMirrorWanted(aloop::usbHostState()), std::memory_order_relaxed);
        }
        if (!g_bootQuiet.load(std::memory_order_relaxed) && (bootCheckMs += kStallWatchStepMs) >= kBootDoneCheckMs) {
            bootCheckMs = 0;
            if (access(kBootDonePath, F_OK) == 0) g_bootQuiet.store(true, std::memory_order_release);
        }
        const uint64_t count = audioLoopCount().load(std::memory_order_relaxed);
        if (count != lastCount || g_reopenRequested.load(std::memory_order_acquire)) {
            lastCount = count;
            stuckMs = 0;
            continue;
        }
        const bool streamsStarting = count <= g_streamsStartedAtLoop.load(std::memory_order_relaxed) + 1;
        if ((stuckMs += kStallWatchStepMs) < (streamsStarting ? kStreamStartStallMs : kStallReopenMs)) continue;
        stuckMs = 0;
        g_droppingStalledStreams.store(true);
        g_reopenRequested.store(true);
        if (g_inAlsaWait.load()) {
            if (const InstrumentPcm* act = g_instrumentRoute.active()) {
                if (act->cap) snd_pcm_drop(act->cap);
                if (act->play) snd_pcm_drop(act->play);
            }
        }
        g_droppingStalledStreams.store(false);
    }
}

static void noteInstrumentShape(const InstrumentPcm& in) {
    g_telem.instrumentShape = (int)shapeOf(in);
    snprintf(g_telem.instrumentCapture, sizeof g_telem.instrumentCapture, "%s", in.cap ? in.capDev.c_str() : "");
    snprintf(g_telem.instrumentPlayback, sizeof g_telem.instrumentPlayback, "%s", in.play ? in.playDev.c_str() : "");
}

struct PlaybackPacing {
    int ring = 0;
    int period = 0;
    int gate = 0;
    int setpoint = 0;
    bool paced = true;
};

static PlaybackPacing playbackPacingOf(const InstrumentPcm& in, int block, int gateConfig) {
    if (!in.play) {
        PlaybackPacing none;
        none.paced = false;
        return none;
    }
    snd_pcm_uframes_t ringFrames = 0;
    snd_pcm_uframes_t periodFrames = 0;
    if (snd_pcm_get_params(in.play, &ringFrames, &periodFrames) < 0 || ringFrames == 0) {
        ringFrames = (snd_pcm_uframes_t)(in.periods * in.periodFrames);
        periodFrames = (snd_pcm_uframes_t)in.periodFrames;
    }
    PlaybackPacing p;
    p.ring = (int)ringFrames;
    p.period = periodFrames > 0 ? (int)periodFrames : block;
    p.gate = aloop::playbackGateFrames(p.ring, block, gateConfig);
    p.setpoint = aloop::pacedSetpointFrames(p.gate, block);
    p.paced = !aloop::ringBoundsPlayback(p.ring, block, p.period);
    return p;
}

static double sleepFrames(int frames, int rate) {
    timespec ts{};
    ts.tv_sec = frames / rate;
    ts.tv_nsec = (long)((frames % rate) * 1000000000LL / rate);
    nanosleep(&ts, nullptr);
    return frames * 1000.0 / rate;
}


static bool sameInstrumentShape(const InstrumentPcm& a, const InstrumentPcm& b) {
    return a.rate == b.rate && a.periods == b.periods && a.capCh == b.capCh && a.playCh == b.playCh &&
           a.capFmt == b.capFmt && a.playFmt == b.playFmt && shapeOf(a) == shapeOf(b);
}

static void closeInstrumentPcm(InstrumentPcm* in) {
    if (!in) return;
    if (in->cap) snd_pcm_close(in->cap);
    if (in->play) snd_pcm_close(in->play);
    delete in;
}

static void instrumentChannelWants(int& capWant, int& playWant) {
    capWant = g_cfg.channels < 2 ? 2 : g_cfg.channels;
    playWant = g_cfg.stereoOut && capWant < 4 ? 4 : capWant;
}

static bool openInstrumentDirections(InstrumentPcm& in) {
    in.cap = nullptr;
    in.play = nullptr;
    const int capErr = in.capDev.empty() ? -ENOENT : snd_pcm_open(&in.cap, in.capDev.c_str(), SND_PCM_STREAM_CAPTURE, 0);
    if (capErr < 0) in.cap = nullptr;
    const int playErr = in.playDev.empty() ? -ENOENT : snd_pcm_open(&in.play, in.playDev.c_str(), SND_PCM_STREAM_PLAYBACK, 0);
    if (playErr < 0) in.play = nullptr;
    const bool usable = (in.cap || in.play) && (capErr >= 0 || directionAbsent(capErr)) && (playErr >= 0 || directionAbsent(playErr));
    if (usable) return true;
    if (in.cap) snd_pcm_close(in.cap);
    if (in.play) snd_pcm_close(in.play);
    in.cap = nullptr;
    in.play = nullptr;
    return false;
}

static InstrumentPcm* openStandbyInstrument(const std::string& routeKey) {
    const InstrumentPcm* act = g_instrumentRoute.active();
    const aloop::AudioSetup setup = aloop::audioSetupOfRouteKey(routeKey);
    InstrumentPcm* in = new InstrumentPcm;
    in->capDev = setup.captureDev;
    in->playDev = setup.playbackDev;
    in->dev = setup.hasPlayback() ? setup.playbackDev : setup.captureDev;
    in->ko2 = aloop::deviceIsKo2(in->dev, g_cfg.ko2DeviceMatch, aloop::procAsoundRoot());
    const int period = aloop::instrumentPeriodFrames(in->ko2, g_cfg.ko2PeriodFrames, g_cfg.blockSize);
    bool ok = openInstrumentDirections(*in);
    if (ok && act) {
        ok = configureInstrumentPair(*in, act->rate, act->capCh, act->playCh, period) && sameInstrumentShape(*in, *act);
        if (!ok)
            fprintf(stderr, "[audio] standby %s not taken: it runs %u Hz, %d/%d ch, %d periods, formats %d/%d, shape %d, wanted %u Hz, %d/%d ch, %d periods, formats %d/%d, shape %d -- the running device stays\n",
                    in->dev.c_str(), in->rate, in->capCh, in->playCh, in->periods, (int)in->capFmt, (int)in->playFmt, (int)shapeOf(*in),
                    act->rate, act->capCh, act->playCh, act->periods, (int)act->capFmt, (int)act->playFmt, (int)shapeOf(*act));
    } else if (ok) {
        int capWant = 0, playWant = 0;
        instrumentChannelWants(capWant, playWant);
        ok = configureInstrument(*in, period, capWant, playWant);
        if (ok) g_cfg.sampleRate = (int)in->rate;
    }
    if (!ok) {
        closeInstrumentPcm(in);
        return nullptr;
    }
    in->cardId = routeKey;
    return in;
}

static bool reopenInstrument(InstrumentPcm& in) {
    const InstrumentPcm was = in;
    if (in.cap) snd_pcm_close(in.cap);
    if (in.play) snd_pcm_close(in.play);
    in.cap = nullptr;
    in.play = nullptr;
    if (!openInstrumentDirections(in)) return false;
    const int period = aloop::instrumentPeriodFrames(in.ko2, g_cfg.ko2PeriodFrames, g_cfg.blockSize);
    if (configureInstrumentPair(in, was.rate, was.capCh, was.playCh, period) && sameInstrumentShape(in, was)) return true;
    if (in.cap) snd_pcm_close(in.cap);
    if (in.play) snd_pcm_close(in.play);
    in.cap = nullptr;
    in.play = nullptr;
    return false;
}

static void raiseKo2IrqThread(const InstrumentPcm& route) {
    static int raisedBus = -1;
    if (!route.ko2) return;
    const int index = aloop::cardIndexOfDevice(route.dev);
    if (index < 0) return;
    char cardDevice[64];
    snprintf(cardDevice, sizeof cardDevice, "/sys/class/sound/card%d/device", index);
    char resolved[4096];
    if (!realpath(cardDevice, resolved)) return;
    const int bus = aloop::usbBusOfSysfsPath(resolved);
    if (bus < 0 || bus == raisedBus) return;
    raisedBus = bus;
    const std::string action = "ohci_hcd:usb" + std::to_string(bus);
    const int irq = aloop::irqOfAction(aloop::readWholeFile("/proc/interrupts"), action);
    const int tid = irq < 0 ? -1 : aloop::tidOfIrqThread(irq);
    if (tid < 0) {
        fprintf(stderr, "[irq] %s host IRQ thread not found -- left at its priority\n", action.c_str());
        return;
    }
    if (aloop::setFifoPriority(tid, 90) != 0) {
        fprintf(stderr, "[irq] %s host IRQ thread -> SCHED_FIFO 90 refused: %s\n", action.c_str(), strerror(errno));
        return;
    }
    fprintf(stderr, "[irq] ohci usb%d host IRQ thread -> SCHED_FIFO 90\n", bus);
}

static const char* const kShapeNames[] = { "duplex", "split", "playback", "capture" };

static void announceInstrumentRoute(const InstrumentPcm& route) {
    fprintf(stderr, "[audio] instrument route: %s (%s: capture %s, playback %s)\n", route.dev.c_str(), kShapeNames[(int)shapeOf(route)],
            route.cap ? route.capDev.c_str() : "none", route.play ? route.playDev.c_str() : "none");
    if (route.ko2) fprintf(stderr, "[input] KO2 is the instrument: its capture is kept out of the master and cue mix\n");
    raiseKo2IrqThread(route);
}

static void awaitInstrumentRoute() {
    bool announced = false;
    int waitMs = 500;
    while (g_running.load()) {
        const std::string want = aloop::desiredAudioSetupKey(g_cfg.instrumentDevice, g_cfg.instrumentDeviceMatch, g_cfg.ko2DeviceMatch, g_cfg.audioDevice);
        if (want.empty()) {
            if (!announced) {
                fprintf(stderr, "[audio] no audio interface yet -- retrying the card list until one opens\n");
                announced = true;
            }
            waitMs = 500;
        } else if (aloop::adoptRoute(g_instrumentRoute, want, openStandbyInstrument, closeInstrumentPcm, aloop::procAsoundRoot())) {
            break;
        } else {
            waitMs = std::min(waitMs * 2, 30000);
        }
        struct timespec ts{waitMs / 1000, (long)(waitMs % 1000) * 1000000L};
        nanosleep(&ts, nullptr);
    }
    if (const InstrumentPcm* first = g_instrumentRoute.active()) {
        g_instrument = *first;
        announceInstrumentRoute(*first);
    }
}

bool AudioThread::instrumentLost() const { return g_instrumentRoute.failed(); }

void AudioThread::followInstrumentRoute() {
    static aloop::StandbyRetry retry;
    static std::string announcedCard;
    if (!g_instrumentRoute.active() || !g_running.load()) return;
    const std::string want = aloop::desiredAudioSetupKey(g_cfg.instrumentDevice, g_cfg.instrumentDeviceMatch, g_cfg.ko2DeviceMatch, g_cfg.audioDevice);
    const bool wantsSwitch = !want.empty() && (want != g_instrumentRoute.active()->cardId || g_instrumentRoute.failed());
    timespec nowTs;
    clock_gettime(CLOCK_MONOTONIC, &nowTs);
    const int64_t nowMicros = (int64_t)nowTs.tv_sec * 1000000 + nowTs.tv_nsec / 1000;
    if (wantsSwitch && !retry.mayTry(want, nowMicros)) return;
    if (aloop::followRoute(g_instrumentRoute, want, openStandbyInstrument, closeInstrumentPcm, aloop::procAsoundRoot())) {
        fprintf(stderr, "[audio] standby %s opened (capture|playback) -- the audio thread switches at its next block\n", want.c_str());
    } else if (wantsSwitch && !g_instrumentRoute.hasStaged()) {
        retry.refused(want, nowMicros);
    }
    const InstrumentPcm* cur = g_instrumentRoute.active();
    if (cur && cur->cardId != announcedCard) {
        announcedCard = cur->cardId;
        announceInstrumentRoute(*cur);
    }
}
#endif

static LooperParamSlots looperParamSlotsOf(ParamStore& params) {
    LooperParamSlots slots;
    const auto slotOf = [&](int looper, const char* field) {
        char name[32];
        snprintf(name, sizeof name, "looper%d/%s", looper, field);
        return params.getSlot(name);
    };
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
        slots.play[lp] = slotOf(lp, "play");
        slots.volume[lp] = slotOf(lp, "vol");
        slots.sidechain[lp] = slotOf(lp, "sidechainsrc");
        slots.latencyBias[lp] = slotOf(lp, "latencybias");
    }
    return slots;
}

static void offerCuratedShelf() {
    offerTheOtherShelves();
    std::string text;
    JsonValue shelf;
    if (!readTextFile("/opt/aloop/web/shelf.json", text, 1u << 20) || !JsonValue::parse(text, shelf)) return;
    for (const JsonValue& sound : shelf["sounds"].items)
        offerCanonicalSound((int)sound["number"].number());
}

static void* worker(void*) {
    setFlushToZero();
    const int N = g_cfg.blockSize;
    const int ch = g_cfg.channels;
#ifdef ALOOP_HAVE_ALSA
    {
        awaitInstrumentRoute();
        aloop::bootMark("instrument open");
    }
#endif
    g_activeSampleRate.store(g_cfg.sampleRate, std::memory_order_release);
    const float blockSeconds = (float)N / (float)g_cfg.sampleRate;
    aloop::openTheEnginesFlight((uint32_t)g_cfg.sampleRate);
    aloop::BlockRecord blockRecord;
    blockRecord.configure(g_cfg.sampleRate, N);
    aloop::StateSum stateSum;
    uint64_t captureBreaksSaid = 0, playbackBreaksSaid = 0, synthFallbacksSaid = 0;
    float tempoSaid = 0.0f;
    int tempoRebaseSaid = -1;
    bool tempoSyncedSaid = false;
    int64_t audioSampleCount = 0;
    int64_t armSampleOfLooper[AudioThread::Telemetry::kLoopers] = {};
    ArmLeads armLeads;
    double recordEndOfComputedBlockMicros = 0.0;
    PhrasePosition nextBlockPhrase{};
    bool recWasOnLooper[AudioThread::Telemetry::kLoopers] = {};
    double lastTakeSpanSamples = 0.0;
    uint64_t lastTakeArmLocal = 0;

    const int wireCh = (ch < 2) ? 2 : ch;
#ifdef ALOOP_HAVE_ALSA
    const int capCh = g_instrument.capCh > 0 ? g_instrument.capCh : wireCh;
    const int playCh = g_instrument.playCh > 0 ? g_instrument.playCh : wireCh;
    const PcmFormat capFmt = g_instrument.capFmt;
    const PcmFormat playFmt = g_instrument.playFmt;
    const int capBytes = pcmBytes(capFmt);
    const int playBytes = pcmBytes(playFmt);
    std::vector<uint8_t> capRaw((size_t)(N + 1) * capCh * capBytes, 0);
    std::vector<uint8_t> playRaw((size_t)N * playCh * playBytes, 0);
    std::vector<float> capFloat((size_t)N * capCh, 0.0f);
    std::vector<float> playFloat((size_t)N * playCh, 0.0f);
    std::vector<float> capFloatWide((size_t)(N + 1) * capCh, 0.0f);
    std::vector<float> playFloatWide((size_t)(N + 1) * playCh, 0.0f);
    std::vector<float> playLast((size_t)N * playCh, 0.0f);
    std::vector<uint8_t> playRawWide((size_t)(N + 1) * playCh * playBytes, 0);
    bool playConcealed = false;
    bool stereoOut = g_cfg.stereoOut && playCh >= 4;
    if (g_cfg.stereoOut && !stereoOut)
        fprintf(stderr, "[audio] stereo_out=1 needs 4 playback channels, device has %d -- falling back to master/cue\n", playCh);
#endif

    std::vector<int16_t> otgBuf((size_t)(N + 1) * wireCh, 0);
    std::vector<float> mirrorStretched((size_t)N + 1, 0.0f);
    float mirrorBefore = 0.0f;
    int mirrorFrames = N;
    long mirrorRingFrames = 0;
    std::vector<float> fin((size_t)N, 0.0f), fout((size_t)N, 0.0f);
    std::vector<float> prevLoopSum((size_t)N, 0.0f);
    std::vector<float> prevFiltOut((size_t)N, 0.0f);

    auto preStagePtr = std::make_unique<aloop::PreStage>();
    aloop::PreStage& preStage = *preStagePtr;
    preStage.init((int)g_cfg.sampleRate, N);
    FaustUI fuiPre; preStage.buildUserInterface(&fuiPre);
    auto faustPostPtr = std::make_unique<aloop::PostStage>();
    aloop::PostStage& faustPost = *faustPostPtr;
    faustPost.init((int)g_cfg.sampleRate, N);
    FaustUI fuiPost; faustPost.buildUserInterface(&fuiPost);
    auto loopEnginePtr = std::make_unique<LoopEngine>(&samplePool());
    LoopEngine& loopEngine = *loopEnginePtr;
    FaustUI fuiLoop; loopEngine.buildUserInterface(&fuiLoop);
    auto looperDeskPtr = std::make_unique<LooperDesk>(&samplePool(), (int)g_cfg.sampleRate);
    LooperDesk& looperDesk = *looperDeskPtr;
    auto loopJournalPtr = std::make_unique<LoopJournal>(samplePool(), (int)g_cfg.sampleRate);
    LoopJournal& loopJournal = *loopJournalPtr;
    LooperParamSlots returningSlots{};
    if (g_params && loopJournal.recover() == LoopJournal::Recovery::Restored) {
        returningSlots = looperParamSlotsOf(*g_params);
        if (g_link) g_link->imposeTempo(loopJournal.restoredSessionBpm());
    }
    loopJournal.start();
    int blocksAwaitingRestore = 0;
    float clearAllNow = 0.0f;
    float effSpeedNow = 1.0f;
    float masterLenNow = 0.0f;
    float sidechainEnvNow = 0.0f;
    float recordedBeatsNow = 16.0f;
    BeatSource beatNow;
    bool sequencerRuns = false;
    std::vector<float> engineLoopSum((size_t)N, 0.0f);
    std::vector<float> mixOnlyBuf((size_t)N, 0.0f);
    std::vector<float> ko2RecordBuf((size_t)N, 0.0f);
    std::vector<float> prevKo2RecordBuf((size_t)N, 0.0f);
    std::vector<float> loopKo2Buf((size_t)N, 0.0f);
    std::vector<float> prevLoopKo2Buf((size_t)N, 0.0f);
    std::vector<float> rawKo2Cur((size_t)N + 1, 0.0f);
    std::vector<float> rawKo2Prev((size_t)N + 1, 0.0f);
    std::vector<float> recordFeedBuf((size_t)N + 1, 0.0f);
    int rawKo2CurLen = N;
    int rawKo2PrevLen = N;
    int rawFeedLen = N;
    bool rawFeedWide = false;
    std::vector<float> loopRecordBuf((size_t)N, 0.0f);
    std::vector<float> recordTapBuf((size_t)N, 0.0f);
    std::vector<double> masterPhaseBuf((size_t)N, 0.0);
    std::vector<float> freeXposeBuf((size_t)N, 0.0f);
    std::vector<float> xposeNoteBuf[kTransposeVoices];
    std::vector<float> xposeGateBuf[kTransposeVoices];
    for (int v = 0; v < kTransposeVoices; v++) {
        xposeNoteBuf[v].assign((size_t)N, 0.0f);
        xposeGateBuf[v].assign((size_t)N, 0.0f);
    }
    std::vector<float> preFilterOutBuf((size_t)N, 0.0f);
    std::vector<float> loopHarmonyWetBuf((size_t)N, 0.0f);
    std::vector<float> masterInBuf((size_t)N, 0.0f);
    std::vector<float> loopSumPreBuf((size_t)N, 0.0f);
    aloop::VolumeEffects& volumeEffects = aloop::volumeEffects();
    aloop::LiveVolume liveVolume(N);
    double freeBeatAtTheTake = 0.0;
    double phaseBefore = 0.0;
    bool firstTakeBegins = false;
    volumeEffects.audioPlaysThem();
    LoopSends loopSends(N);
    const auto stripAsHeard = std::make_unique<LoopStrip>();
    uint32_t shelfKitsSeen = 0;
    const auto loopSpace = std::make_unique<LoopSpace>();
    loopSpace->init((int)g_cfg.sampleRate, N);
    g_drumStripOwner = std::make_unique<aloop::DrumStrip>(N);
    g_drumSpaceOwner = std::make_unique<aloop::LoopSpace>();
    aloop::DrumStrip& drumStrip = *g_drumStripOwner;
    aloop::LoopSpace& drumSpace = *g_drumSpaceOwner;
    drumSpace.init((int)g_cfg.sampleRate, N);
    g_sampler->setDrumBus(&drumStrip);
    aloop::LoopDrive liveDrive;
    for (const LoopValue v : { LoopValue::Filter, LoopValue::Delay, LoopValue::Reverb, LoopValue::Pitch, LoopValue::Decay, LoopValue::Drive, LoopValue::Start }) loopStrip().audioPlays(v);
    std::vector<float> cueWetBuf((size_t)N, 0.0f);
    std::vector<float> audGainBlock((size_t)N, 0.0f);
    std::vector<float> masterBlock((size_t)N, 0.0f);
    std::vector<float> cueBlock((size_t)N, 0.0f);
    float* fins[15] = {
        fin.data(), engineLoopSum.data(),
        freeXposeBuf.data(),
        xposeNoteBuf[0].data(), xposeGateBuf[0].data(),
        xposeNoteBuf[1].data(), xposeGateBuf[1].data(),
        xposeNoteBuf[2].data(), xposeGateBuf[2].data(),
        xposeNoteBuf[3].data(), xposeGateBuf[3].data(),
        xposeNoteBuf[4].data(), xposeGateBuf[4].data(),
        xposeNoteBuf[5].data(), xposeGateBuf[5].data(),
    };
    float* preOuts[4] = {
        preFilterOutBuf.data(), loopHarmonyWetBuf.data(), masterInBuf.data(), loopSumPreBuf.data(),
    };
    float* postIns[18] = {
        cueWetBuf.data(), cueWetBuf.data(), loopSumPreBuf.data(), loopHarmonyWetBuf.data(),
        freeXposeBuf.data(),
        xposeNoteBuf[0].data(), xposeGateBuf[0].data(),
        xposeNoteBuf[1].data(), xposeGateBuf[1].data(),
        xposeNoteBuf[2].data(), xposeGateBuf[2].data(),
        xposeNoteBuf[3].data(), xposeGateBuf[3].data(),
        xposeNoteBuf[4].data(), xposeGateBuf[4].data(),
        xposeNoteBuf[5].data(), xposeGateBuf[5].data(),
    };
    const auto slotNamed = [](const char* name) { return g_params ? g_params->getSlot(name) : -1; };
    int sidechainSrcSlot[AudioThread::Telemetry::kLoopers];
    int hasContentSlot[AudioThread::Telemetry::kLoopers];
    for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
        char name[32];
        snprintf(name, sizeof name, "looper%d/sidechainsrc", lp);
        sidechainSrcSlot[lp] = slotNamed(name);
        snprintf(name, sizeof name, "looper%d/hascontent", lp);
        hasContentSlot[lp] = slotNamed(name);
    }
    const int halfSpeedSlot = slotNamed("cmd/halfspeed");
    const int doubleSpeedSlot = slotNamed("cmd/doublespeed");
    const int stopAllSlot = slotNamed("cmd/stopall");
    const int monitorFoldSlot = slotNamed("fx/monitorfold");
    const int keysMultimodeSlot = slotNamed("fx/keys/multimode");
    const int pitchSlot = slotNamed("fx/pitch");
    const int pitchbendEngagedSlot = slotNamed("fx/pitchbend_engaged");
    const int pitchbendSlot = slotNamed("fx/pitchbend");
    aloop::PitchDial pitchDial;
    pitchDial.init(g_cfg.sampleRate, N);
    const int microrepeatDivSlot = slotNamed("fx/microrepeat_div");
    const int masterLenSlot = slotNamed("cmd/master_len");
    const int masterLooperSlot = slotNamed("cmd/master_looper");
    const int recordedBpmSlot = slotNamed("cmd/recorded_bpm");
    const int recordedBeatsSlot = slotNamed("cmd/recorded_beats");
    const int shuffleModeSlot = slotNamed("fx/shuffle/mode");
    const int sustainSlot = slotNamed("cmd/sustain");
    const int sustainLatchSlot = slotNamed("cmd/sustain_latch");
    const int fxBankSlot = slotNamed("cmd/fx_bank");
    const int quantAllBeatsSlot = slotNamed(kQuantAllBeatsParam);
    const int keyHarmonySlot = slotNamed(kKeyHarmonyParam);
    const int barsToTheDropSlot = slotNamed(kBarsToTheDropParam);
    int inputRecordableSlot[kApcInputRouteCount];
    for (int c = 0; c < kApcInputRouteCount; c++) inputRecordableSlot[c] = slotNamed(inputRecordableParamName(c));
    const float kFoldStepPerSample = 1.0f / (kFoldRampSeconds * (float)g_cfg.sampleRate);
    const float kLoopDirectPole = powf(kLoopDirectPolePerReferenceBlock, blockSeconds / kReferenceBlockSeconds);
    float inputRecGain[kApcInputRouteCount] = { 1.0f, 1.0f };
    aloop::InputLevels inputLevels;
    int inputLevelSlot[aloop::kLevelledInputs];
    for (int c = 0; c < aloop::kLevelledInputs; c++) inputLevelSlot[c] = slotNamed(aloop::kInputLevelParams[c]);
    float loopDirectGateNow = 1.0f;
    float audGainNow = 0.0f;
    constexpr float kAudStepPerSample = 1.0f / 256.0f;
    struct ResolvedControl { int slot; float* zone; };
    std::vector<ResolvedControl> resolvedControls;
    if (g_params) g_params->forEach([&](const std::string& target, int slotIdx) {
        const std::string zone = targetToZone(target);
        if (zone.empty()) return;
        for (FaustUI* ui : { &fuiLoop, &fuiPre, &fuiPost })
            if (float* cell = ui->cellNamed(zone)) {
                resolvedControls.push_back({ slotIdx, cell });
                return;
            }
    });
    struct LooperTelemetryZones { float* rec=nullptr; float* play=nullptr; float* vol=nullptr; float* level=nullptr; float* writeidx=nullptr; float* wraplen=nullptr; float* readpos=nullptr; float* stateflags=nullptr; float* bias=nullptr; };
    LooperTelemetryZones looperTelemetryZones[AudioThread::Telemetry::kLoopers];
    float* looperLenZone[AudioThread::Telemetry::kLoopers] = {nullptr};
    float* mlbZone = nullptr;
    float* recordedBeatsZone = nullptr;
    float* semisZone = nullptr;
    float* engagedZone = nullptr;
    float* divZone = nullptr;
    float* monitorFoldFaustZone = nullptr;
    float* glitchFoldFaustZone = nullptr;
    float* sustainGateFaustZone = nullptr;
    {
        char z[32];
        auto resolveZone = [&]() -> float* {
            for (const FaustUI* ui : { &fuiLoop, &fuiPre, &fuiPost })
                if (float* cell = ui->cellNamed(z)) return cell;
            return nullptr;
        };
        for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
            auto& tz = looperTelemetryZones[lp];
            snprintf(z, sizeof z, "looper%2d/rec",  lp);         tz.rec      = resolveZone();
            snprintf(z, sizeof z, "looper%2d/play", lp);         tz.play     = resolveZone();
            snprintf(z, sizeof z, "looper%2d/vol",  lp);         tz.vol      = resolveZone();
            snprintf(z, sizeof z, "looper%2d/level", lp);        tz.level    = resolveZone();
            snprintf(z, sizeof z, "looper%2d/writeidx", lp);     tz.writeidx = resolveZone();
            snprintf(z, sizeof z, "looper%2d/wraplen", lp);      tz.wraplen  = resolveZone();
            snprintf(z, sizeof z, "looper%2d/readposdiag2", lp); tz.readpos  = resolveZone();
            snprintf(z, sizeof z, "looper%2d/stateflagsdiag", lp); tz.stateflags = resolveZone();
            snprintf(z, sizeof z, "looper%2d/latencybias", lp);   tz.bias      = resolveZone();
            LooperDesk::Zones deskZones;
            deskZones.rec = tz.rec;
            snprintf(z, sizeof z, "looper%2d/finishreq", lp);     deskZones.finishReq = resolveZone();
            snprintf(z, sizeof z, "looper%2d/finishtarget", lp);  deskZones.finishTarget = resolveZone();
            snprintf(z, sizeof z, "looper%2d/erase", lp);         deskZones.erase = resolveZone();
            looperDesk.bind(lp, deskZones);
        }
        for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
            snprintf(z, sizeof z, "looper%2d/len", lp);
            looperLenZone[lp] = resolveZone();
        }
        snprintf(z, sizeof z, "MLB");                 mlbZone              = resolveZone();
        snprintf(z, sizeof z, "RECORDEDBEATS");        recordedBeatsZone    = resolveZone();
        snprintf(z, sizeof z, "SEMIS");                semisZone            = resolveZone();
        snprintf(z, sizeof z, "ENGAGED");              engagedZone          = resolveZone();
        snprintf(z, sizeof z, "DIV");                  divZone              = resolveZone();
        snprintf(z, sizeof z, "MONITORFOLD");          monitorFoldFaustZone = resolveZone();
        snprintf(z, sizeof z, "GLITCHFOLD");           glitchFoldFaustZone  = resolveZone();
        snprintf(z, sizeof z, "SUSTAINGATE");          sustainGateFaustZone = resolveZone();
    }
    int xposeNoteSlot[kTransposeVoices];
    int xposeGateSlot[kTransposeVoices];
    {
        char z[32];
        for (int v = 0; v < kTransposeVoices; v++) {
            snprintf(z, sizeof z, "fx/xpose%d/note", v);
            xposeNoteSlot[v] = g_params ? g_params->getSlot(z) : -1;
            snprintf(z, sizeof z, "fx/xpose%d/gate", v);
            xposeGateSlot[v] = g_params ? g_params->getSlot(z) : -1;
        }
    }
    int mixControlSlot[aloop::kMixControlCount];
    for (int k = 0; k < aloop::kMixControlCount; k++) mixControlSlot[k] = slotNamed(aloop::kMixControls[k].name);
    aloop::MixDials mixDials;
    std::vector<float> rawLoopSum((size_t)N, 0.0f);
    std::vector<float> rawFiltTap((size_t)N, 0.0f);
    std::vector<float> inputFxOut((size_t)N, 0.0f);
    float* postOuts[4] = { fout.data(), rawLoopSum.data(), rawFiltTap.data(), inputFxOut.data() };

    g_sampler->setSampleRate((float)g_cfg.sampleRate);
    SequencerVoices* const sequencerVoices = g_sequencerOwner.get();
    std::vector<int32_t> samplerBuf((size_t)N + 1, 0);
    std::vector<int32_t> samplerLiveBuf((size_t)N, 0);
    std::vector<float> synthBuf((size_t)N, 0.0f);
    std::thread([N] {
        sched_param normal{};
        pthread_setschedparam(pthread_self(), SCHED_OTHER, &normal);
        const int cores = configuredCpuCount();
        cpu_set_t all;
        CPU_ZERO(&all);
        for (int c = 0; c < cores && c < CPU_SETSIZE; c++) CPU_SET(c, &all);
        pthread_setaffinity_np(pthread_self(), sizeof all, &all);
        int voices = g_cfg.synthVoices > 0 ? g_cfg.synthVoices : defaultSynthVoices(cores, cpuIsInOrderArm());
        rtarena::init((size_t)std::max(1, g_cfg.synthArenaMb) << 20);
        g_synthOwner = std::make_unique<SurgeSynth>();
        if (!g_synthOwner->init((float)g_cfg.sampleRate, voices)) {
            fprintf(stderr, "[synth] no surge engine in this build; the keybed stays on the transpose voices\n");
            return;
        }
        int core = g_cfg.synthCore >= -1 ? g_cfg.synthCore : (g_cfg.userFxCore != g_cfg.homeFxCore ? g_cfg.userFxCore : -1);
        g_synthOwner->setDepth(cpuIsInOrderArm() ? SurgeSynth::kMaxDepth : SurgeSynth::kMaxDepth - 1);
        if (core >= 0 && core < cores && core != g_cfg.homeFxCore)
            g_synthOwner->startWorker(core, g_cfg.rtPriority, N);
        g_synth.store(g_synthOwner.get(), std::memory_order_release);
        offerCuratedShelf();
    }).detach();

    g_homeFxOwner = std::make_unique<Lv2Host>();
    g_userFxOwner = std::make_unique<Lv2Host>();
    g_dubSpaceOwner = std::make_unique<aloop::DubSpace>();
    g_dubSpaceOwner->init((int)g_cfg.sampleRate, N);
    aloop::DubSpace& dubSpace = *g_dubSpaceOwner;
    g_swirlOwner = std::make_unique<aloop::Swirl>();
    g_swirlOwner->init((int)g_cfg.sampleRate, N);
    aloop::Swirl& swirl = *g_swirlOwner;
    g_mixPunchOwner = std::make_unique<aloop::MixPunch>();
    g_mixPunchOwner->init((int)g_cfg.sampleRate, N);
    aloop::MixPunch& mixPunch = *g_mixPunchOwner;
    double samplesPerBeat = 0.5 * (double)g_cfg.sampleRate;
    const int fromTopSlot = slotNamed("cmd/from_top");
    aloop::FromTheTop fromTheTop;
    aloop::JumpSmoother loopsAtTheTop;
    aloop::SourceCut sourceCut;
    sourceCut.init((int)g_cfg.sampleRate, N);
    Lv2Host& userFx = *g_userFxOwner;
    g_buildStationOwner = std::make_unique<aloop::BuildStation>();
    g_buildStationOwner->init((int)g_cfg.sampleRate, N);
    aloop::BuildStation& buildStation = *g_buildStationOwner;
    g_cloudStationOwner = std::make_unique<aloop::CloudStation>();
    g_cloudStationOwner->init((int)g_cfg.sampleRate, N);
    aloop::CloudStation& cloudStation = *g_cloudStationOwner;
    std::vector<float> loopsForCloud((size_t)N, 0.0f);
    std::thread([N, ch] {
        Lv2Host& homeFxLoad = *g_homeFxOwner;
        for (const aloop::StationControl& c : aloop::kBuildControlTable) homeFxLoad.bindInternalControl(c.name, g_buildStationOwner->controlCell(c.name));
        for (const aloop::StationControl& c : aloop::kCloudControlTable) homeFxLoad.bindInternalControl(c.name, g_cloudStationOwner->controlCell(c.name));
        g_homeFx.store(g_homeFxOwner.get(), std::memory_order_release);
        Lv2Host& userFxLoad = *g_userFxOwner;
        userFxLoad.loadDir(g_cfg.userDir, g_cfg.userFxCore);
        userFxLoad.connect(N, ch, (double)g_cfg.sampleRate);
        aloop::bootMark("effects loaded");
        g_fxLoaded.store(true, std::memory_order_release);
    }).detach();

    g_usbRecorderOwner = std::make_unique<UsbRecorder>(g_cfg.usbMountPoint, g_cfg.sampleRate, g_cfg.usbChunkMinutes, g_cfg.usbChunkCount);
    if (g_cfg.usbRecordEnabled) {
        g_usbRecorder = g_usbRecorderOwner.get();
        g_usbRecorder->start();
    }

    g_codedRendererOwner = std::make_unique<CodedKitRenderer>();
    g_performanceStoreOwner = std::make_unique<PerformanceStore>(g_cfg.usbMountPoint, g_cfg.sampleRate,
        std::vector<std::string>{ "/run/aloop/factory-kits", "/media/mmcblk*/factory-kits", "/media/sd*/factory-kits", "/media/nvme*/factory-kits" },
        g_codedRendererOwner.get());
    g_performanceStore.store(g_performanceStoreOwner.get(), std::memory_order_release);

#ifdef ALOOP_HAVE_ALSA
    snd_pcm_t* cap = g_instrument.cap;
    snd_pcm_t* play = g_instrument.play;
    if (!cap && !play) {
        fprintf(stderr, "[audio] shut down before an instrument interface opened\n");
    } else {
        noteInstrumentShape(g_instrument);

        snd_pcm_t* otgPlay = nullptr;
        bool otgReady = false;
        if (snd_pcm_open(&otgPlay, g_cfg.audioDevice.c_str(), SND_PCM_STREAM_PLAYBACK, SND_PCM_NONBLOCK) == 0) {
            snd_pcm_hw_params_t* ohw;
            snd_pcm_hw_params_alloca(&ohw);
            snd_pcm_hw_params_any(otgPlay, ohw);
            snd_pcm_hw_params_set_access(otgPlay, ohw, SND_PCM_ACCESS_RW_INTERLEAVED);
            snd_pcm_hw_params_set_format(otgPlay, ohw, SND_PCM_FORMAT_S16_LE);
            snd_pcm_hw_params_set_channels(otgPlay, ohw, wireCh);
            unsigned int otgRate = (unsigned int)g_cfg.sampleRate;
            snd_pcm_hw_params_set_rate_near(otgPlay, ohw, &otgRate, nullptr);
            snd_pcm_uframes_t otgPeriod = (snd_pcm_uframes_t)N * 4;
            snd_pcm_hw_params_set_period_size_near(otgPlay, ohw, &otgPeriod, nullptr);
            snd_pcm_uframes_t otgBufFrames = otgPeriod * 4;
            snd_pcm_hw_params_set_buffer_size_near(otgPlay, ohw, &otgBufFrames);
            if (snd_pcm_hw_params(otgPlay, ohw) == 0) {
                snd_pcm_sw_params_t* osw;
                snd_pcm_sw_params_alloca(&osw);
                snd_pcm_sw_params_current(otgPlay, osw);
                snd_pcm_sw_params_set_start_threshold(otgPlay, osw, otgPeriod);
                snd_pcm_sw_params_set_avail_min(otgPlay, osw, otgPeriod);
                snd_pcm_sw_params(otgPlay, osw);
                snd_pcm_prepare(otgPlay);
                mirrorRingFrames = (long)otgBufFrames;
                otgReady = true;
            }
        }
        if (!otgReady) {
            fprintf(stderr, "[audio] OTG gadget mirror (%s) unavailable — instrument-device audio is unaffected, gadget mirror stays off until it appears\n", g_cfg.audioDevice.c_str());
            if (otgPlay) { snd_pcm_close(otgPlay); otgPlay = nullptr; }
        }

        timespec lastReadTs{}; bool haveLastReadTs = false;
        double roundTripEstSamples = -1.0;
        double roundTripWindowSum = 0.0;
        int    roundTripWindowBlocks = 0;
        int    roundTripUpdates = 0;
        PlaybackPacing pacing = playbackPacingOf(g_instrument, N, g_cfg.playbackGateFrames);
        aloop::DuplexRateServo duplexServo(N, g_cfg.sampleRate / N, pacing.setpoint);
        auto heldRoundTripFrames = [&]() { return aloop::RoundTripHold::heldFrames(pacing.ring, pacing.period, g_cfg.roundTripFrames); };
        auto landingRoundTripFrames = [&]() { return aloop::RoundTripHold::landingFrames(pacing.ring, pacing.period, g_cfg.roundTripFrames); };
        aloop::RoundTripHold roundTripHold(g_cfg.sampleRate / N, heldRoundTripFrames(), landingRoundTripFrames());
        aloop::GapWitness gapWitness(g_cfg.sampleRate / N);
        double pacedMs = 0.0;
        int pacedFrames = 0;
        auto adaptiveGateFor = [&](const PlaybackPacing& p) {
            return aloop::AdaptivePlaybackGate(p.gate, aloop::playbackGateFrames(p.ring, N, g_cfg.playbackGateCeilingFrames),
                                               p.period, (double)g_cfg.sampleRate / N);
        };
        aloop::AdaptivePlaybackGate adaptiveGate = adaptiveGateFor(pacing);
        auto gateFixedFor = [&](const PlaybackPacing& p) {
            return p.gate >= aloop::playbackGateFrames(p.ring, N, g_cfg.playbackGateCeilingFrames);
        };
        bool gateFixed = gateFixedFor(pacing);
        g_telem.playbackGateSamples = (float)pacing.gate;
        const double kExpectedPeriodMs = (double)N / g_cfg.sampleRate * 1000.0;
        const double kStallMs = 5.0;
        int signalReportBlocks = (int)(3.0 * g_cfg.sampleRate / N);
        float signalCapPeak[2] = {0.0f, 0.0f};
        float signalPlayPeak[2] = {0.0f, 0.0f};
        setRealtimeSelf(g_cfg.homeFxCore, g_cfg.rtPriority);
        const std::vector<uint8_t> headStartSilence(playRaw.size(), 0);
        g_debugTap.configure(&samplePool(), g_cfg.debugTapSeconds * g_cfg.sampleRate / N * N);
        uint64_t tapLateSeen = 0;
        bool captureXrunLastBlock = false;
        aloop::LostTime lostTime;
        auto primePlayback = [&](int frames) {
            int primed = 0;
            while (primed < frames) {
                const int n = std::min(N, frames - primed);
                const snd_pcm_sframes_t w = snd_pcm_writei(play, headStartSilence.data(), (snd_pcm_uframes_t)n);
                if (w <= 0) break;
                primed += (int)w;
            }
            return primed;
        };
        auto startFillFrames = [&]() { return pacing.paced ? pacing.gate : pacing.ring; };
        aloop::BlockClock blockClock;
        blockClock.configure((double)g_cfg.sampleRate);
        int64_t framesTimed = 0;
        struct StreamStart { int prepCap; int prepPlay; int primed; bool linked; };
        auto startStreams = [&](bool dropFirst) {
            g_streamsStartedAtLoop.store(audioLoopCount().load(std::memory_order_relaxed), std::memory_order_relaxed);
            if (dropFirst) {
                if (cap) snd_pcm_drop(cap);
                if (play) snd_pcm_drop(play);
            }
            StreamStart s{ cap ? snd_pcm_prepare(cap) : 0, play ? snd_pcm_prepare(play) : 0, 0, false };
            s.linked = cap && play && snd_pcm_link(cap, play) == 0;
            if (cap && !s.linked) snd_pcm_start(cap);
            if (play) s.primed = primePlayback(startFillFrames());
            if (s.linked) {
                if (snd_pcm_state(cap) != SND_PCM_STATE_RUNNING) snd_pcm_start(cap);
                snd_pcm_unlink(cap);
            }
            g_telem.streamsLinked = s.linked;
            blockClock.restart();
            roundTripHold.streamsStarted(heldRoundTripFrames(), landingRoundTripFrames());
            gapWitness.streamsStarted();
            return s;
        };
        auto restartDuplex = [&]() { startStreams(true); };
        auto startDuplex = [&]() {
            const StreamStart s = startStreams(false);
            fprintf(stderr, "[audio] instrument start: %d of %d frames primed, %s (ring %d, period %d, gate %d, setpoint %d; prepare %d %d, streams %s)\n",
                    s.primed, startFillFrames(), pacing.paced ? "paced to the gate" : "held by the ring", pacing.ring, pacing.period, pacing.gate, pacing.setpoint,
                    s.prepCap, s.prepPlay, s.linked ? "started together" : "started apart");
        };
        auto playFillFrames = [&]() {
            const snd_pcm_sframes_t avail = snd_pcm_avail_update(play);
            if (avail < 0) return 0;
            return pacing.ring - (int)std::min<snd_pcm_sframes_t>(avail, pacing.ring);
        };
        struct QueueNow {
            int frames = 0;
            snd_pcm_sframes_t delay = 0;
            double micros = 0.0;
            bool running = false;
        };
        std::vector<uint8_t> pcmStatusStorage(snd_pcm_status_sizeof(), 0);
        snd_pcm_status_t* const pcmStatus = reinterpret_cast<snd_pcm_status_t*>(pcmStatusStorage.data());
        auto queueNow = [&](snd_pcm_t* pcm) {
            QueueNow now;
            if (snd_pcm_status(pcm, pcmStatus) < 0) return now;
            const snd_pcm_state_t state = snd_pcm_status_get_state(pcmStatus);
            if (state != SND_PCM_STATE_RUNNING && state != SND_PCM_STATE_PREPARED) return now;
            const snd_pcm_sframes_t avail = (snd_pcm_sframes_t)snd_pcm_status_get_avail(pcmStatus);
            const snd_pcm_sframes_t queued = pcm == play ? pacing.ring - avail : avail;
            now.frames = (int)std::max<snd_pcm_sframes_t>(0, queued);
            now.running = state == SND_PCM_STATE_RUNNING;
            now.delay = now.running ? snd_pcm_status_get_delay(pcmStatus) : queued;
            snd_htimestamp_t stamp{};
            snd_pcm_status_get_htstamp(pcmStatus, &stamp);
            if (stamp.tv_sec == 0 && stamp.tv_nsec == 0) clock_gettime(CLOCK_MONOTONIC, &stamp);
            now.micros = (double)stamp.tv_sec * 1e6 + (double)stamp.tv_nsec * 1e-3;
            return now;
        };
        auto captureBacklogFrames = [&]() {
            const snd_pcm_sframes_t avail = snd_pcm_avail_update(cap);
            return avail < 0 ? 0 : (int)avail;
        };
        auto pacePlayback = [&]() {
            if (!pacing.paced) return;
            for (int attempt = 0; attempt < aloop::kPlaybackPaceAttempts; attempt++) {
                const int wait = aloop::playbackWaitFrames(playFillFrames(), pacing.gate, pacing.period);
                if (wait <= 0) return;
                pacedMs += sleepFrames(wait, g_cfg.sampleRate);
                pacedFrames += wait;
            }
        };
        auto dropCaptureFrames = [&](int excess) {
            while (excess > 0) {
                const int n = std::min(excess, N + 1);
                const snd_pcm_sframes_t d = snd_pcm_readi(cap, capRaw.data(), (snd_pcm_uframes_t)n);
                if (d <= 0) return;
                excess -= (int)d;
                lostTime.discarded((int)d);
            }
        };
        auto discardCapture = [&]() {
            if (!pacing.paced) return;
            dropCaptureFrames(aloop::captureDiscardFrames(captureBacklogFrames(), N, pacing.period,
                                                          aloop::playbackRoomFrames(playFillFrames(), pacing.gate)));
        };
        auto refillAfterUnderrun = [&]() {
            if (pacing.paced) {
                primePlayback(pacing.gate);
                return;
            }
            if (!cap) {
                primePlayback(std::max(0, pacing.ring - N - playFillFrames()));
                return;
            }
            const int backlog = captureBacklogFrames();
            dropCaptureFrames(aloop::ringOverflowFrames(pacing.ring, N, backlog));
            primePlayback(aloop::ringRefillFrames(pacing.ring, N, backlog));
        };
        auto observeGate = [&](int lateFrames, bool xrun) {
            if (gateFixed || !adaptiveGate.observe(lateFrames, xrun)) return;
            pacing.gate = adaptiveGate.gate();
            pacing.setpoint = aloop::pacedSetpointFrames(pacing.gate, N);
            duplexServo.setSetpoint(pacing.setpoint);
            g_telem.playbackGateSamples = (float)pacing.gate;
        };
        std::thread(watchAudioStalls).detach();
        if (g_cfg.duplexRestart) restartDuplex();
        else startDuplex();
        bool reprimeDue = false;
        bool reprimeAllowed = true;
        int quietBlocks = 0;
        const int quietBlocksForReprime = (int)(kReprimeQuietSeconds * g_cfg.sampleRate / N);
        aloop::SoftKneeCounts masterKnee;
        aloop::SoftKneeCounts cueKnee;
        aloop::SoftKneeCounts usbKnee;
        aloop::MirrorWriteBackoff mirrorBackoff;
        aloop::MirrorPace mirrorPace(mirrorRingFrames);
        while (g_running.load()) {
            std::atomic<uint64_t>& loopCount = audioLoopCount();
            loopCount.store(loopCount.load(std::memory_order_relaxed) + 1, std::memory_order_relaxed);
            if (g_instrumentRoute.hasStaged()) {
                if (const InstrumentPcm* next = g_instrumentRoute.swapIfStaged()) {
                    cap = next->cap;
                    play = next->play;
                    pacing = playbackPacingOf(*next, N, g_cfg.playbackGateFrames);
                    duplexServo.setSetpoint(pacing.setpoint);
                    duplexServo.reset();
                    adaptiveGate = adaptiveGateFor(pacing);
                    gateFixed = gateFixedFor(pacing);
                    g_telem.playbackGateSamples = (float)pacing.gate;
                    noteInstrumentShape(*next);
                    aloop::noteHeard(aloop::FlightKind::RouteChanged, 0, cap ? 1u : 0u, play ? 1u : 0u);
                    restartDuplex();
                    playConcealed = true;
                    lostTime.streamBroke();
                }
            }
            if (g_reopenRequested.load(std::memory_order_acquire)) {
                while (g_droppingStalledStreams.load()) {}
                InstrumentPcm* stalled = g_instrumentRoute.active();
                const bool reopened = stalled && reopenInstrument(*stalled);
                cap = stalled ? stalled->cap : nullptr;
                play = stalled ? stalled->play : nullptr;
                if (reopened) {
                    g_telem.stallReopens++;
                    g_instrumentRoute.markHealthy();
                    restartDuplex();
                    playConcealed = true;
                } else {
                    g_telem.reopenFailures++;
                    g_instrumentRoute.markFailed();
                }
                duplexServo.reset();
                lostTime.streamBroke();
                g_debugTap.mark(DebugTap::kCaptureXrun);
                g_reopenRequested.store(false, std::memory_order_release);
            }
            if (!cap && !play) {
                sleepFrames(N, g_cfg.sampleRate);
                continue;
            }
            if (reprimeDue) {
                reprimeDue = false;
                reprimeAllowed = false;
                restartDuplex();
                duplexServo.reset();
                lostTime.streamBroke();
                g_telem.reprimes++;
            }
            const bool duplex = cap && play;
            const bool fxLoaded = g_fxLoaded.load(std::memory_order_acquire);
            if (duplex) pacePlayback();
            timespec nowTs; clock_gettime(CLOCK_MONOTONIC, &nowTs);
            if (haveLastReadTs) {
                double gapMs = (nowTs.tv_sec - lastReadTs.tv_sec) * 1000.0 + (nowTs.tv_nsec - lastReadTs.tv_nsec) / 1e6 - pacedMs;
                if (gapMs > kExpectedPeriodMs * 1.5 && diagGapAllow()) {
                    fprintf(stderr, "[diag-gap] t=%ld.%03ld readi gap=%.3fms (expected ~%.3fms)\n",
                            (long)nowTs.tv_sec, nowTs.tv_nsec / 1000000, gapMs, kExpectedPeriodMs);
                }
            }
            lastReadTs = nowTs;
            haveLastReadTs = true;
            pacedMs = 0.0;
            int lateFrames = 0;
            int dropCap = 0;
            snd_pcm_sframes_t r = N;
            int capBacklog = 0;
            snd_pcm_sframes_t capDelayFrames = 0;
            int64_t lostFrames = 0;
            double blockOutputMicros = (double)nowTs.tv_sec * 1e6 + (double)nowTs.tv_nsec * 1e-3;
            double recordFirstMicros = 0.0;
            const bool usbHostListens = g_usbMirrorWanted.load(std::memory_order_relaxed);
            g_telem.mirrorHostListening = usbHostListens;
            if (cap) {
                lateFrames = gateFixed || !duplex ? 0 : aloop::captureLateFrames(captureBacklogFrames(), N, pacing.period, pacedFrames);
                pacedFrames = 0;
                if (duplex) discardCapture();
                timespec readStartTs; clock_gettime(CLOCK_MONOTONIC, &readStartTs);
                dropCap = duplex && pacing.paced ? duplexServo.captureDrop() : 0;
                g_inAlsaWait.store(true);
                r = snd_pcm_readi(cap, capRaw.data(), N + dropCap);
                g_inAlsaWait.store(false);
                timespec readEndTs; clock_gettime(CLOCK_MONOTONIC, &readEndTs);
                {
                    double readMs = (readEndTs.tv_sec - readStartTs.tv_sec) * 1000.0 + (readEndTs.tv_nsec - readStartTs.tv_nsec) / 1e6;
                    if (readMs > kStallMs) g_telem.stallReadi++;
                    if (readMs > kExpectedPeriodMs * 1.5 && diagGapAllow()) {
                        fprintf(stderr, "[diag-gap] t=%ld.%03ld readi ITSELF took=%.3fms (expected ~%.3fms)\n",
                                (long)readEndTs.tv_sec, readEndTs.tv_nsec / 1000000, readMs, kExpectedPeriodMs);
                    }
                }
                if (r < 0 && g_reopenRequested.load(std::memory_order_acquire)) continue;
                if (r < 0 && g_instrumentRoute.failed()) {
                    sleepFrames(N, g_cfg.sampleRate);
                    publishTelemetry();
                    continue;
                }
                if (r < 0) {
                    g_telem.xruns++;
                    g_telem.xrunsCapture++;
                    captureXrunLastBlock = true;
                    if (quietBlocks > 0) reprimeAllowed = true;
                    lostTime.streamBroke();
                    duplexServo.reset();
                    roundTripHold.streamBroke();
                    blockClock.restart();
                    g_debugTap.mark(DebugTap::kCaptureXrun);
                    if (snd_pcm_recover(cap, (int)r, 1) < 0) g_instrumentRoute.markFailed();
                    if (g_cfg.duplexRestart) {
                        restartDuplex();
                    } else if (play) {
                        if (playConcealed) std::fill(playFloat.begin(), playFloat.end(), 0.0f);
                        else aloop::concealMirror(playFloat.data(), playLast.data(), N, playCh);
                        playConcealed = true;
                        floatToPcm(playFloat.data(), playFmt, playRaw.data(), N * playCh);
                        const snd_pcm_sframes_t cw = snd_pcm_writei(play, playRaw.data(), N);
                        if (cw < 0) snd_pcm_recover(play, (int)cw, 1);
                        if (!pacing.paced) primePlayback(pacing.ring - playFillFrames());
                    }
                    observeGate(lateFrames, true);
                    publishTelemetry();
                    continue;
                }
                const QueueNow capNow = queueNow(cap);
                capBacklog = capNow.frames;
                capDelayFrames = capNow.delay;
                if (capNow.micros > 0.0) recordFirstMicros = capNow.micros - (double)(capBacklog + r) * 1e6 / g_cfg.sampleRate;
                if (capNow.micros > 0.0) lostFrames = lostTime.settle(capNow.micros * 1e-6 * g_cfg.sampleRate - capBacklog, audioSampleCount);
                if (!play && capNow.running) {
                    blockClock.observe(framesTimed, capNow.micros - (double)(capBacklog + r) * 1e6 / g_cfg.sampleRate);
                    blockOutputMicros = blockClock.microsAt(framesTimed);
                    framesTimed += r;
                }
                for (int c = 0; c < aloop::kLevelledInputs; c++) {
                    const float dial = g_params ? g_params->heardBySlot(inputLevelSlot[c], aloop::kInputLevelAtUnity) : aloop::kInputLevelAtUnity;
                    inputLevels.aimAt(c, dial);
                }
                if (dropCap > 0) {
                    pcmToFloat(capRaw.data(), capFmt, capFloatWide.data(), (N + 1) * capCh);
                    inputLevels.apply(capFloatWide.data(), N + 1, capCh);
                    aloop::dropFrameSeam(capFloatWide.data(), capFloat.data(), N, capCh);
                } else {
                    pcmToFloat(capRaw.data(), capFmt, capFloat.data(), N * capCh);
                    inputLevels.apply(capFloat.data(), N, capCh);
                }
            } else {
                if (pacing.paced) {
                    pacePlayback();
                } else {
                    g_inAlsaWait.store(true);
                    const int waited = snd_pcm_wait(play, kPlaybackRoomWaitMs);
                    g_inAlsaWait.store(false);
                    if (waited < 0 && g_instrumentRoute.failed()) {
                        sleepFrames(N, g_cfg.sampleRate);
                        publishTelemetry();
                        continue;
                    }
                    if (waited < 0 && !g_reopenRequested.load(std::memory_order_acquire)) {
                        g_telem.xruns++;
                        g_telem.xrunsPlayback++;
                        lostTime.streamBroke();
                        blockClock.restart();
                        g_debugTap.mark(DebugTap::kPlaybackXrun);
                        if (quietBlocks > 0) reprimeAllowed = true;
                        if (snd_pcm_recover(play, waited, 1) < 0) g_instrumentRoute.markFailed();
                        else refillAfterUnderrun();
                        playConcealed = true;
                    }
                }
                const QueueNow room = queueNow(play);
                if (room.micros > 0.0) lostFrames = lostTime.settle(room.micros * 1e-6 * g_cfg.sampleRate + room.frames, audioSampleCount);
            }
            audioSampleCount += lostFrames;
            aloop::flightFrame().store((uint64_t)audioSampleCount, std::memory_order_relaxed);
            if (lostFrames > 0) aloop::noteHeard(aloop::FlightKind::FramesLost, 0, (uint32_t)lostFrames, (uint32_t)((uint64_t)lostFrames >> 32));
            g_telem.skippedFrames += (uint64_t)lostFrames;
            rawFeedLen = N + dropCap;
            rawFeedWide = dropCap > 0;
            timespec graphStartTs; clock_gettime(CLOCK_MONOTONIC, &graphStartTs);
            const double cpuStartMicros = aloop::microsOfClock(CLOCK_THREAD_CPUTIME_ID);
            const double soundInHandMicros = cap && recordFirstMicros > 0.0 ? recordFirstMicros + (double)N * 1e6 / g_cfg.sampleRate : 0.0;
            const bool concealedBefore = playConcealed;
            double writeWaitMicros = 0.0;
            double synthRenderNs = 0.0;
            if (play && blockClock.primed()) {
                const int trimSamples = g_cfg.latencyTrimSamples + g_liveLatencyTrimSamples.load(std::memory_order_relaxed);
                blockOutputMicros = blockClock.microsAt(framesTimed) + kDacShareOfLatencyTrim * (double)trimSamples * 1e6 / g_cfg.sampleRate;
            }
            if (!cap) recordFirstMicros = blockOutputMicros;
            g_telem.blockOutputUs = blockOutputMicros;
            g_telem.outputLatencyUs = blockOutputMicros - ((double)nowTs.tv_sec * 1e6 + (double)nowTs.tv_nsec * 1e-3);
            if (signalReportBlocks > 0) {
                for (int i = 0; i < N; i++) {
                    const float* frame = capFloat.data() + (size_t)i * capCh;
                    for (int c = 0; c < capCh; c++) {
                        float a = std::fabs(frame[c]);
                        float& pk = signalCapPeak[c < 2 ? c : 1];
                        if (a > pk) pk = a;
                    }
                }
            }

            float monitorFoldVal = 0.0f;
            float microrepeatDivVal = 0.0f;
            float masterLenVal = 0.0f;
            int masterLooper = 0;
            bool peerGrid = false;
            float recordedBpmVal = 0.0f;
            AdoptStep adoption = AdoptStep::None;
            int adoptedAtFrame = 0;
            bool loopsReturned = false;
            double returnedMasterPhase = 0.0;
            if (g_params) {
                if (loopJournal.restorePending() && recordedBeatsSlot >= 0 &&
                    (blockClock.primed() || ++blocksAwaitingRestore >= kLongestRestoreWaitBlocks)) {
                    const int64_t framesAway = loopJournal.framesSkippedUntil(blockOutputMicros);
                    returnedMasterPhase = loopJournal.firstBlockMasterPhase(framesAway);
                    const LoopJournal::Controls& back = loopJournal.restoredControls();
                    loopsReturned = loopJournal.applyRestore(loopEngine, framesAway);
                    for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
                        const uint32_t bit = 1u << lp;
                        g_params->setBySlot(returningSlots.volume[lp], back.volume[lp]);
                        g_params->setBySlot(returningSlots.sidechain[lp], back.sidechain & bit ? 1.0f : 0.0f);
                        g_params->setBySlot(returningSlots.latencyBias[lp], back.latencyBias[lp]);
                        g_params->setBySlot(returningSlots.play[lp], back.playing & bit ? 1.0f : 0.0f);
                    }
                    g_params->setBySlot(recordedBpmSlot, (float)back.bpm);
                    g_params->setBySlot(recordedBeatsSlot, (float)back.beats);
                    g_params->setBySlot(masterLooperSlot, (float)back.masterLooper);
                    g_params->setBySlot(masterLenSlot, (float)back.masterLen);
                    g_telem.loopsReturned = back.loops;
                    g_telem.framesAway = framesAway;
                    aloop::noteHeard(aloop::FlightKind::LoopsReturned, 0, (uint32_t)framesAway, (uint32_t)((uint64_t)framesAway >> 32));
                }
                if (PerformanceStore* const store = g_performanceStore.load(std::memory_order_relaxed)) {
                    adoption = store->adoptBlock(loopEngine, g_sampler, N, nextBlockPhrase);
                    if (adoption == AdoptStep::Adopted) {
                        adoptedAtFrame = store->adoptedAtFrame();
                        aloop::noteHeard(aloop::FlightKind::PerformanceAdopted, 0, (uint32_t)adoptedAtFrame);
                        const PerformanceControls& loaded = store->loadedControls();
                        const LooperParamSlots& slots = store->looperSlots();
                        for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
                            const uint32_t bit = 1u << lp;
                            g_params->setBySlot(slots.volume[lp], loaded.volume[lp]);
                            g_params->setBySlot(slots.sidechain[lp], loaded.sidechain & bit ? 1.0f : 0.0f);
                            g_params->setBySlot(slots.latencyBias[lp], 0.0f);
                            g_params->setBySlot(slots.play[lp], loaded.playing & bit ? 1.0f : 0.0f);
                        }
                        g_params->setBySlot(recordedBpmSlot, (float)loaded.bpm);
                        g_params->setBySlot(recordedBeatsSlot, (float)loaded.beats);
                        g_params->setBySlot(masterLooperSlot, 0.0f);
                        g_params->setBySlot(masterLenSlot, (float)loaded.masterLen);
                        store->releaseAdopted();
                    }
                }
                if (ShelfPlace asked; soundShelf().takeAskedKit(shelfKitsSeen, asked)) {
                    const PerformanceStore* const store = g_performanceStore.load(std::memory_order_relaxed);
                    if (const Sampler::Bank* const kit = store && g_sampler ? store->shelfKit(asked) : nullptr) {
                        g_sampler->playBank(*kit);
                        soundShelf().kitPlays(asked);
                        aloop::noteHeard(aloop::FlightKind::KitTaken, 0, (uint32_t)asked.family, (uint32_t)asked.place);
                    }
                }
                for (auto& rc : resolvedControls) *rc.zone = g_params->heardBySlot(rc.slot);
                stripAsHeard->copyFrom(loopStrip());
                const float masterLenBeforeTheCommands = g_params->getBySlot(masterLenSlot);
                looperDesk.beginBlock(loopEngine, N, looperCommands(), [&](int64_t pressRawMicros) {
                    return ArmLeads::pressedAfterBlock(recordFirstMicros, (double)pressRawMicros + monotonicMinusRawMicros(), g_cfg.sampleRate, N);
                });
                armLeads.take(looperDesk, recordFirstMicros, g_cfg.sampleRate, N);
                for (int k = 0; k < aloop::kMixControlCount; k++)
                    if (mixControlSlot[k] >= 0) aloop::kMixControls[k].in(mixDials) = g_params->heardBySlot(mixControlSlot[k]);
                g_sampler->setDrumLevel(mixDials.drums);
                g_sampler->setDrumShape((int)std::lround(mixDials.drumStrip.pitch), mixDials.drumStrip.decay);
                drumStrip.begin(mixDials.drumStrip, N);
                preStage.setRepeat(mixDials.repeat);
                if (fromTopSlot >= 0) fromTheTop.hear(g_params->getBySlot(fromTopSlot));
                clearAllNow = adoption == AdoptStep::Fading || looperDesk.clearAll() > 0.5f ? 1.0f : 0.0f;
                monitorFoldVal = g_params->getBySlot(monitorFoldSlot);
                microrepeatDivVal = g_params->getBySlot(microrepeatDivSlot);
                const float masterLenAfterThem = g_params->getBySlot(masterLenSlot);
                masterLenVal = masterLenAfterThem <= 0.0f && masterLenBeforeTheCommands > 0.0f ? masterLenBeforeTheCommands : masterLenAfterThem;
                std::atomic_thread_fence(std::memory_order_acquire);
                peerGrid = g_params->getBySlot(masterLooperSlot) < -0.5f;
                masterLooper = std::clamp((int)g_params->getBySlot(masterLooperSlot), 0, AudioThread::Telemetry::kLoopers - 1);
                recordedBpmVal = g_params->getBySlot(recordedBpmSlot);
                float manualSpeedMul = 1.0f;
                if (g_params->getBySlot(halfSpeedSlot)   > 0.5f) manualSpeedMul = 0.5f;
                if (g_params->getBySlot(doubleSpeedSlot) > 0.5f) manualSpeedMul = 2.0f;
                g_manualSpeedMul = manualSpeedMul;
                if (g_params->getBySlot(stopAllSlot) > 0.5f) {
                    for (int lp = 0; lp < 20; lp++) {
                        if (looperTelemetryZones[lp].play) *looperTelemetryZones[lp].play = 0.0f;
                    }
                }
                auto holdConstant = [](std::vector<float>& buf, float value) {
                    if (buf[0] != value) std::fill(buf.begin(), buf.end(), value);
                };
                for (int v = 0; v < kTransposeVoices; v++) {
                    holdConstant(xposeNoteBuf[v], g_params->getBySlot(xposeNoteSlot[v]));
                    holdConstant(xposeGateBuf[v], g_params->getBySlot(xposeGateSlot[v]));
                }
                holdConstant(freeXposeBuf, monitorFoldVal > 0.5f ? 1.0f : 0.0f);
                const aloop::PitchDial::Shift shift = pitchDial.turn(g_params->heardBySlot(pitchSlot), g_params->getBySlot(pitchbendEngagedSlot) > 0.5f, g_params->getBySlot(pitchbendSlot));
                if (semisZone) *semisZone = shift.semitones;
                if (engagedZone) *engagedZone = shift.runs ? 1.0f : 0.0f;
                if (divZone) *divZone = microrepeatDivVal;
            }
            {
                audioSampleCount += N;
                firstTakeBegins = false;
                g_telem.audioSampleCount = (uint64_t)audioSampleCount;
                g_telem.writeIdxMicros = recordEndOfComputedBlockMicros;
                g_telem.armLeadSamples = armLeads.last();
                g_telem.armLeadsClamped = armLeads.clamped();
                g_telem.armsHeldBack = looperDesk.armsHeldBack();
                for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
                    auto& tz = looperTelemetryZones[lp];
                    g_telem.looperRec[lp]      = tz.rec      && *tz.rec > 0.5f;
                    const bool recNow = g_telem.looperRec[lp];
                    if (recNow && !recWasOnLooper[lp]) {
                        firstTakeBegins = true;
                        armSampleOfLooper[lp] = audioSampleCount - armLeads.pendingLead(lp);
                    }
                    if (!recNow && recWasOnLooper[lp]) {
                        lastTakeSpanSamples = (double)(audioSampleCount - armSampleOfLooper[lp]);
                        lastTakeArmLocal = (uint64_t)armSampleOfLooper[lp];
                        g_telem.lastTakeSpanSamples = lastTakeSpanSamples;
                        g_telem.lastTakeArmSample = lastTakeArmLocal;
                    }
                    recWasOnLooper[lp] = recNow;
                    g_telem.looperPlay[lp]     = tz.play     && *tz.play > 0.5f;
                    g_telem.looperVol[lp]      = tz.vol      ? *tz.vol : 1.0f;
                    g_telem.looperLevel[lp]    = tz.level    ? *tz.level : 0.0f;
                    g_telem.looperWriteIdx[lp] = tz.writeidx ? *tz.writeidx : 0.0f;
                    g_telem.looperWrapLen[lp]  = tz.wraplen  ? *tz.wraplen : 0.0f;
                    g_telem.looperReadPos[lp]  = tz.readpos  ? *tz.readpos : 0.0f;
                    g_telem.looperStateFlags[lp] = tz.stateflags ? *tz.stateflags : -1.0f;
                    g_telem.looperLatencyBias[lp] = tz.bias ? *tz.bias : -1.0f;
                    if (g_params) {
                        g_telem.looperHasContent[lp] = g_params->getBySlot(hasContentSlot[lp]) > 0.5f;
                    } else {
                        g_telem.looperHasContent[lp] = false;
                    }
                }
            }
            if (adoption == AdoptStep::Adopted) {
                armSampleOfLooper[0] = audioSampleCount + adoptedAtFrame;
            }
            g_telem.monitorMode = g_params && monitorFoldVal > 0.5f;
            g_telem.glitchEngaged = g_params && microrepeatDivVal > 0.5f;
            bool anyAudible = false;
            for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
                if (g_telem.looperPlay[lp] || g_telem.looperRec[lp]) { anyAudible = true; break; }
            }
            bool linkDrivingLength = false;
            const bool haveTake = g_params && g_params->getBySlot(recordedBeatsSlot, 0.0f) >= 1.0f;
            LinkSnapshot linkSnap{};
            if (g_link) {
                linkSnap = g_link->audioRead();
                g_telem.linkSynced = linkSnap.synced;
                g_telem.bpm = linkSnap.bpm;
                g_telem.linkPeers = linkSnap.peerCount;
                g_telem.linkPlaying = linkSnap.isPlaying;
                if ((float)linkSnap.bpm != tempoSaid || linkSnap.rebaseSeq != tempoRebaseSaid || linkSnap.synced != tempoSyncedSaid) {
                    tempoSaid = (float)linkSnap.bpm;
                    tempoRebaseSaid = linkSnap.rebaseSeq;
                    tempoSyncedSaid = linkSnap.synced;
                    aloop::noteHeard(aloop::FlightKind::TempoHeard, linkSnap.synced ? 1 : 0, aloop::bitsOf(tempoSaid), (uint32_t)linkSnap.loopPhaseMicroBeats);
                }
                if (linkSnap.synced && linkSnap.bpm > 1.0) {
                    linkDrivingLength = true;
                    if (!haveTake) {
                        double beatsPerBar = 4.0;
                        double samplesPerBeat = (g_cfg.sampleRate * 60.0) / linkSnap.bpm;
                        double lenSamples = samplesPerBeat * beatsPerBar;
                        for (int lp = 0; lp < 20; lp++) {
                            if (looperLenZone[lp]) *looperLenZone[lp] = (float)lenSamples;
                        }
                        if (mlbZone) *mlbZone = (float)(lenSamples / kMicrorepeatBlockSamples);
                        if (recordedBeatsZone) *recordedBeatsZone = (float)beatsPerBar;
                    }
                }
            }
            if ((!linkDrivingLength || haveTake) && g_params) {
                if (mlbZone) *mlbZone = masterLenVal > 0.0f ? (masterLenVal / (float)kMicrorepeatBlockSamples) : 0.0f;
            }
            static double linkPhaseTrim = 0.0;
            constexpr double kLinkPhaseTrimPerSample = 0.00005;
            constexpr double kLinkPhaseTrimMax = 0.03;
            float linkSpeedRatio = 1.0f;
            bool linkVarispeedEngaged = false;
            if (linkDrivingLength && g_params && g_link) {
                float recordedBpm = recordedBpmVal;
                if (recordedBpm > 1.0f && linkSnap.bpm > 1.0) {
                    linkSpeedRatio = (float)linkSnap.bpm / recordedBpm;
                    linkVarispeedEngaged = true;
                }
            }
            const bool manualPunchActive = std::fabs(g_manualSpeedMul - 1.0f) > 0.3f;
            if (!linkVarispeedEngaged || manualPunchActive) linkPhaseTrim = 0.0;
            {
                float effSpeed = g_manualSpeedMul * linkSpeedRatio;
                effSpeedNow = effSpeed;
                g_telem.effSpeed = effSpeed;
            }
            {
                static bool wasLinkDriving = false;
                static double masterPhaseSamples = 0.0;
                static double standaloneQuantumPhaseSamples = 0.0;
                static int64_t lastLinkPhaseMicroBeats = -1;
                static int lastRebaseSeqSeen = -1;
                static bool resnapAfterRebasePending = false;
                static double lastLinkBpmSeen = 0.0;
                static int tempoStableBlocks = 0;
                double masterPhaseSlope = 1.0;
                static double grooveFreeBeatPos = 0.0;
                int shuffleModeNow = shuffleModeSlot >= 0 && g_params
                    ? (int)g_params->getBySlot(shuffleModeSlot) : 0;
                if (shuffleModeNow < 0) shuffleModeNow = 0;
                if (shuffleModeNow > 4) shuffleModeNow = 4;
                g_telem.shuffleMode = shuffleModeNow;

                float masterLen = masterLenVal;
                float recordedBeatsShared = g_params ? g_params->getBySlot(recordedBeatsSlot, 0.0f) : 0.0f;
                const bool recordedBeatsValid = recordedBeatsShared >= 1.0f;
                g_telem.masterLenSamples = masterLen;
                g_telem.recordedBeats = recordedBeatsShared;
                if (!recordedBeatsValid) recordedBeatsShared = 16.0f;
                if ((!linkDrivingLength || haveTake) && recordedBeatsZone) *recordedBeatsZone = recordedBeatsShared;
                double beatLenSamplesShared = masterLen > 0.0f
                    ? (double)masterLen / (double)recordedBeatsShared
                    : (double)g_cfg.sampleRate * 0.5;
                double grooveBpmNow = (double)recordedBpmVal * (double)g_telem.effSpeed;
                if (grooveBpmNow <= 1.0) grooveBpmNow = (double)linkSnap.bpm;
                if (grooveBpmNow <= 1.0) grooveBpmNow = 120.0;
                double grooveBeatLen = (g_cfg.sampleRate * 60.0) / grooveBpmNow;
                g_telem.grooveBeatLenSamples = (float)grooveBeatLen;

                static bool awaitingImposeRebase = false;
                static int imposeRebaseSeqAtRequest = 0;
                static double prevMasterLen = 0.0;
                bool masterJustCreated = masterLen > 0.0f && (prevMasterLen <= 0.0f || adoption == AdoptStep::Adopted || loopsReturned);
                static aloop::LostGrid lostGrid;
                if (masterLen <= 0.0f && prevMasterLen > 0.0)
                    lostGrid.keep(prevMasterLen, masterPhaseSamples + (double)N * (double)linkSpeedRatio, audioSampleCount);
                prevMasterLen = masterLen;
                if (masterJustCreated) {
                    if (loopsReturned) armSampleOfLooper[masterLooper] = audioSampleCount + (int64_t)N - std::llround(returnedMasterPhase);
                    const int64_t pressSample = armSampleOfLooper[masterLooper];
                    const double samplesSincePress = (double)(audioSampleCount - pressSample);
                    double phaseAtFirstFrame = aloop::phaseWithin(loopsReturned ? returnedMasterPhase : samplesSincePress, (double)masterLen);
                    if (!loopsReturned && adoption != AdoptStep::Adopted && !peerGrid)
                        lostGrid.resume((double)masterLen, pressSample, audioSampleCount, (double)linkSpeedRatio, phaseAtFirstFrame);
                    const aloop::GridBirth birth = aloop::gridBirth(phaseAtFirstFrame, N, (double)linkSpeedRatio, (double)masterLen);
                    masterPhaseSamples = birth.beforeTheBlock;
                    g_telem.createAudioSamples = (double)audioSampleCount;
                    g_telem.createSpanSamples = samplesSincePress;
                    g_telem.createMasterLen = (double)masterLen;
                    g_telem.createPhaseSamples = birth.atFirstFrame;
                    linkPhaseTrim = 0.0;
                    if (g_link && !peerGrid) {
                        const int64_t loopMicros = (int64_t)((double)masterLen / g_cfg.sampleRate * 1e6);
                        const double phaseZeroHeardMicros = blockOutputMicros -
                            birth.atFirstFrame / std::max(1e-6, (double)linkSpeedRatio) * 1e6 / g_cfg.sampleRate;
                        g_link->requestPhaseImpose(0.0, (int64_t)phaseZeroHeardMicros - loopMicros, (double)recordedBeatsShared);
                        awaitingImposeRebase = true;
                        imposeRebaseSeqAtRequest = linkSnap.rebaseSeq;
                        g_telem.imposeAudioSamples = (double)audioSampleCount;
                        g_telem.imposeTargetSamples = (double)pressSample - (double)masterLen;
                    }
                }

                if (lostFrames > 0 && !loopsReturned) {
                    const LoopEngine::Inputs held{ nullptr, nullptr, 0.0f, effSpeedNow, g_manualSpeedMul, masterLen, 0.0f, recordedBeatsShared, 0.0f };
                    loopEngine.skip(lostFrames, held);
                    if (!masterJustCreated) masterPhaseSamples += (double)lostFrames * (double)linkSpeedRatio;
                }

                if (masterLen > 0.0f) {
                    if (linkDrivingLength && g_link) {
                        double curBpm = linkSnap.bpm;
                        bool bpmChanged = lastLinkBpmSeen > 0.0 && std::fabs(curBpm - lastLinkBpmSeen) > 0.05;
                        lastLinkBpmSeen = curBpm;
                        tempoStableBlocks = bpmChanged ? 0 : (tempoStableBlocks + 1);
                        const int kTempoStableBlocksThreshold = (int)(g_cfg.sampleRate / (double)N);

                        const double nowMicros = blockOutputMicros;
                        bool haveLinkTarget = false;
                        double linkTargetSamples = 0.0;
                        if (awaitingImposeRebase && linkSnap.rebaseSeq != imposeRebaseSeqAtRequest) awaitingImposeRebase = false;
                        if (recordedBeatsValid && !awaitingImposeRebase && linkSnap.phaseValid && linkSnap.quantumMicroBeats > 0 && linkSnap.captureMicros > 0
                            && std::fabs(linkSnap.loopQuantumBeats - (double)recordedBeatsShared) < 1e-3) {
                            double elapsedMicros = nowMicros - (double)linkSnap.captureMicros;
                            if (elapsedMicros < 0.0) elapsedMicros = 0.0;
                            if (elapsedMicros > 4e6) elapsedMicros = 4e6;
                            double beats = (double)linkSnap.loopPhaseMicroBeats / 1e6
                                         + (elapsedMicros / 1e6) * (linkSnap.bpm / 60.0);
                            double loopBeatPos = std::fmod(beats, (double)recordedBeatsShared);
                            if (loopBeatPos < 0.0) loopBeatPos += recordedBeatsShared;
                            linkTargetSamples = loopBeatPos * beatLenSamplesShared;
                            haveLinkTarget = true;
                            g_telem.linkTargetSamples = linkTargetSamples;
                            g_telem.linkCaptureUs = (double)linkSnap.captureMicros;
                            g_telem.linkNowUs = nowMicros;
                            g_telem.linkLoopPhaseBeats = (double)linkSnap.loopPhaseMicroBeats / 1e6;
                        }

                        const bool linkJoined = !wasLinkDriving && !masterJustCreated;
                        if (linkJoined && haveLinkTarget)
                            wasLinkDriving = true;

                        if (masterJustCreated && haveLinkTarget)
                            lastLinkPhaseMicroBeats = -1;

                        bool freshSnapshot = haveLinkTarget &&
                                             linkSnap.beatPhaseMicroBeats != lastLinkPhaseMicroBeats;
                        if (freshSnapshot) lastLinkPhaseMicroBeats = linkSnap.beatPhaseMicroBeats;

                        if (lastRebaseSeqSeen < 0) {
                            lastRebaseSeqSeen = linkSnap.rebaseSeq;
                        } else if (linkSnap.rebaseSeq != lastRebaseSeqSeen) {
                            lastRebaseSeqSeen = linkSnap.rebaseSeq;
                            resnapAfterRebasePending = true;
                        }

                        const bool joinsAPeerGrid = masterJustCreated && peerGrid;
                        if (haveLinkTarget && (joinsAPeerGrid || (!masterJustCreated && (!anyAudible || resnapAfterRebasePending)))) {
                            masterPhaseSlope = (double)linkSpeedRatio;
                            masterPhaseSamples = linkTargetSamples;
                            linkPhaseTrim = 0.0;
                            tempoStableBlocks = 0;
                            resnapAfterRebasePending = false;
                            g_telem.linkPhaseErrBeats = 0.0f;
                        } else {
                            masterPhaseSlope = (double)linkSpeedRatio + linkPhaseTrim;
                            masterPhaseSamples += (double)N * masterPhaseSlope;
                            if (freshSnapshot) {
                                double halfLen = (double)masterLen * 0.5;
                                double delta = std::fmod(linkTargetSamples - masterPhaseSamples + halfLen, (double)masterLen);
                                if (delta < 0.0) delta += masterLen;
                                delta -= halfLen;
                                g_telem.linkPhaseErrBeats = (float)(delta / beatLenSamplesShared);
                                bool tempoStable = tempoStableBlocks >= kTempoStableBlocksThreshold;
                                if (tempoStable && linkVarispeedEngaged && !manualPunchActive) {
                                    double trim = delta * kLinkPhaseTrimPerSample;
                                    if (trim >  kLinkPhaseTrimMax) trim =  kLinkPhaseTrimMax;
                                    if (trim < -kLinkPhaseTrimMax) trim = -kLinkPhaseTrimMax;
                                    linkPhaseTrim = trim;
                                } else {
                                    linkPhaseTrim = 0.0;
                                }
                            }
                        }
                    } else {
                        masterPhaseSlope = (double)linkSpeedRatio;
                        masterPhaseSamples += (double)N * masterPhaseSlope;
                        wasLinkDriving = false;
                        resnapAfterRebasePending = false;
                        lastLinkBpmSeen = 0.0;
                        tempoStableBlocks = 0;
                        lastLinkPhaseMicroBeats = -1;
                        linkPhaseTrim = 0.0;
                        g_telem.linkPhaseErrBeats = 0.0f;
                    }
                    masterPhaseSamples = std::fmod(masterPhaseSamples, (double)masterLen);
                    if (masterPhaseSamples < 0.0) masterPhaseSamples += masterLen;
                    const bool barIsShared = linkSnap.peerCount > 0 || aloop::clockReceiversRun();
                    if (fromTheTop.beatIsInThisBlock({ masterPhaseSamples, masterPhaseSlope, beatLenSamplesShared, (double)masterLen, N }, barIsShared)) {
                        loopEngine.startEveryLoopAtTheTop(fromTheTop.top());
                        loopsAtTheTop.jump();
                        if (!barIsShared) {
                            masterPhaseSamples = fromTheTop.top().phaseNow;
                            standaloneQuantumPhaseSamples = -fromTheTop.samplesToBeat() - (double)N;
                            linkPhaseTrim = 0.0;
                            if (g_link) {
                                const double topHeardMicros = blockOutputMicros + fromTheTop.samplesToBeat() * 1e6 / g_cfg.sampleRate;
                                g_link->requestPhaseImpose(0.0, (int64_t)topHeardMicros, (double)recordedBeatsShared);
                                awaitingImposeRebase = true;
                                imposeRebaseSeqAtRequest = linkSnap.rebaseSeq;
                            }
                        }
                    }
                    g_telem.masterPhaseBeats = (float)(masterPhaseSamples / beatLenSamplesShared);
                    g_telem.masterPhaseSamples = masterPhaseSamples;
                    if (g_link && recordedBeatsValid) {
                        g_link->publishLoopPhase((int64_t)blockOutputMicros, masterPhaseSamples / beatLenSamplesShared, (double)recordedBeatsShared);
                    }

                    float recordedBpmForQuantum = recordedBpmVal;
                    if (recordedBpmForQuantum > 1.0f) {
                        double quantumSamples = (g_cfg.sampleRate * 60.0 / (double)recordedBpmForQuantum) * 16.0;
                        standaloneQuantumPhaseSamples += (double)N;
                        standaloneQuantumPhaseSamples = std::fmod(standaloneQuantumPhaseSamples, quantumSamples);
                        if (standaloneQuantumPhaseSamples < 0.0) standaloneQuantumPhaseSamples += quantumSamples;
                    } else {
                        standaloneQuantumPhaseSamples = masterPhaseSamples;
                    }
                } else {
                    fromTheTop.forget();
                    masterPhaseSamples = 0.0;
                    wasLinkDriving = false;
                    resnapAfterRebasePending = false;
                    standaloneQuantumPhaseSamples = 0.0;
                    lastLinkPhaseMicroBeats = -1;
                    g_telem.masterPhaseBeats = 0.0f;
                    g_telem.masterPhaseSamples = 0.0;
                    g_telem.linkPhaseErrBeats = 0.0f;
                }
                nextBlockPhrase = masterLen > 0.0f
                    ? PhrasePosition{ masterPhaseSamples + (double)N * masterPhaseSlope, (double)masterLen, masterPhaseSlope }
                    : PhrasePosition{};

                grooveFreeBeatPos += (double)N / grooveBeatLen;
                if (grooveFreeBeatPos > 1.0e9) grooveFreeBeatPos = std::fmod(grooveFreeBeatPos, 4.0);
                {
                    double gatePhase01 = masterLen > 0.0f
                        ? std::fmod(masterPhaseSamples / grooveBeatLen, 4.0) / 4.0
                        : std::fmod(grooveFreeBeatPos, 4.0) / 4.0;
                    if (gatePhase01 < 0.0) gatePhase01 += 1.0;
                    if (gatePhase01 >= 1.0) gatePhase01 = 0.0;
                    const double gateStep01 = (masterLen > 0.0f ? (double)N * masterPhaseSlope : (double)N) / grooveBeatLen / 4.0;
                    const double gateStart01 = masterLen > 0.0f ? gatePhase01 : std::fmod(gatePhase01 - gateStep01 + 1.0, 1.0);
                    const double gateNext01 = masterLen > 0.0f ? std::fmod(gatePhase01 + gateStep01, 1.0) : gatePhase01;
                    faustPost.setGatePhases(gateStart01, gateNext01);
                    buildStation.setGatePhases(gateStart01, gateNext01);
                    if (grooveBeatLen > 0.0) samplesPerBeat = grooveBeatLen;
                }

                const double swingGridBeats = kGrooveSwings[shuffleModeNow].gridBeats;
                double swingDelaySamples = (kGrooveSwings[shuffleModeNow].ratio - 0.5)
                    * 2.0 * swingGridBeats * grooveBeatLen;
                const double swingDelayMaxSamples = kGrooveSwingMaxSeconds * (double)g_cfg.sampleRate;
                if (swingDelaySamples > swingDelayMaxSamples) swingDelaySamples = swingDelayMaxSamples;
                if (masterLen > 0.0f) {
                    aloop::fillSwungPhase({ masterPhaseSamples, masterPhaseSlope, grooveBeatLen, swingGridBeats, swingDelaySamples, (double)masterLen }, N, masterPhaseBuf.data());
                    const double phaseNow = masterPhaseBuf[(size_t)N - 1];
                    liveVolume.beat({ (double)masterLen, beatLenSamplesShared }, phaseNow,
                                    aloop::SongBeat::advanceBetween(phaseBefore, phaseNow, (double)masterLen, (double)N * masterPhaseSlope, N));
                    phaseBefore = phaseNow;
                } else {
                    std::fill(masterPhaseBuf.begin(), masterPhaseBuf.end(), 0.0);
                    if (firstTakeBegins) freeBeatAtTheTake = grooveFreeBeatPos - (double)N / grooveBeatLen;
                    liveVolume.beat({ 0.0, grooveBeatLen }, (grooveFreeBeatPos - freeBeatAtTheTake) * grooveBeatLen, (double)N);
                }
                g_telem.grooveSwingOffsetSamples = (float)(swingDelaySamples < 0.0 ? -swingDelaySamples : swingDelaySamples);
                g_telem.grooveSwingGridBeats = (float)swingGridBeats;
                masterLenNow = masterLen;
                recordedBeatsNow = recordedBeatsShared;
                sequencerRuns = sequencerVoices->sequencer().needsRun();
                if (sequencerRuns) {
                    beatNow.haveLoop = masterLen > 0.0f;
                    beatNow.loopJustCreated = masterJustCreated;
                    beatNow.loopPhaseBeats = masterPhaseSamples / beatLenSamplesShared;
                    beatNow.loopBeats = (double)recordedBeatsShared;
                    beatNow.loopBeatsPerSample = masterPhaseSlope / beatLenSamplesShared;
                    beatNow.haveLink = g_link && linkSnap.phaseValid && linkSnap.bpm > 1.0 && linkSnap.captureMicros > 0;
                    beatNow.freeBeatsPerSample = 1.0 / grooveBeatLen;
                    if (beatNow.haveLink) {
                        const double sinceCapture = (blockOutputMicros - (double)linkSnap.captureMicros) * 1e-6;
                        beatNow.linkBeat = linkSnap.beat + sinceCapture * linkSnap.bpm / 60.0;
                        beatNow.linkBeatsPerSample = linkSnap.bpm / 60.0 / (double)g_cfg.sampleRate;
                    }
                }
                if (linkDrivingLength && g_link) {
                    if (linkSnap.phaseValid && linkSnap.quantumMicroBeats > 0) {
                        double frac = (double)linkSnap.beatPhaseMicroBeats / (double)linkSnap.quantumMicroBeats;
                        if (frac < 0.0) frac = 0.0;
                        if (frac >= 1.0) frac = 0.0;
                        double gridBeat = std::fmod(frac * ((double)linkSnap.quantumMicroBeats / 1e6), 16.0);
                        int idx = (int)gridBeat;
                        if (idx < 0) idx = 0;
                        if (idx > 15) idx = 15;
                        g_telem.gridBeatIndex = idx;
                    } else {
                        g_telem.gridBeatIndex = -1;
                    }
                } else if (masterLen > 0.0f) {
                    float recordedBpmForQuantum = recordedBpmVal;
                    double quantumSamples = recordedBpmForQuantum > 1.0f
                        ? (g_cfg.sampleRate * 60.0 / (double)recordedBpmForQuantum) * 16.0
                        : (double)masterLen;
                    double gridStep = quantumSamples / 16.0;
                    int idx = (int)(standaloneQuantumPhaseSamples / gridStep);
                    if (idx < 0) idx = 0;
                    if (idx > 15) idx = 15;
                    g_telem.gridBeatIndex = idx;
                } else {
                    g_telem.gridBeatIndex = -1;
                }
            }
            float inputRecTarget[kApcInputRouteCount] = { 1.0f, 1.0f };
            if (g_params) {
                for (int c = 0; c < kApcInputRouteCount; c++) {
                    if (inputRecordableSlot[c] >= 0)
                        inputRecTarget[c] = g_params->getBySlot(inputRecordableSlot[c]) > 0.5f ? 1.0f : 0.0f;
                }
            }
            bool inputRouteRamping = false;
            for (int c = 0; c < kApcInputRouteCount; c++) {
                if (inputRecGain[c] != inputRecTarget[c]) inputRouteRamping = true;
                g_telem.inputRecordable[c] = inputRecTarget[c];
                g_telem.inputLevel[c] = g_params ? g_params->getBySlot(inputLevelSlot[c], aloop::kInputLevelAtUnity) : aloop::kInputLevelAtUnity;
            }
            liveVolume.shapeInputs(volumeEffects, capFloat.data(), N, capCh, capFloatWide.data(), rawFeedWide ? rawFeedLen : 0);
            float inPeak = 0.0f;
            const InstrumentPcm* routeNow = g_instrumentRoute.active();
            const bool ko2Instrument = routeNow && routeNow->ko2;
            if (inputRouteRamping) {
                for (int i = 0; i < N; i++) {
                    for (int c = 0; c < kApcInputRouteCount; c++) {
                        float& g = inputRecGain[c];
                        if (g < inputRecTarget[c])      { g += kFoldStepPerSample; if (g > inputRecTarget[c]) g = inputRecTarget[c]; }
                        else if (g > inputRecTarget[c]) { g -= kFoldStepPerSample; if (g < inputRecTarget[c]) g = inputRecTarget[c]; }
                    }
                    const float* frame = capFloat.data() + (size_t)i * capCh;
                    aloop::splitCaptureFrame(frame, capCh, kApcInputRouteCount, inputRecGain, ko2Instrument, fin[i], mixOnlyBuf[i], ko2RecordBuf[i]);
                }
            } else {
                aloop::splitCaptureBlock(capFloat.data(), N, capCh, kApcInputRouteCount, inputRecGain, ko2Instrument,
                                         fin.data(), mixOnlyBuf.data(), ko2RecordBuf.data());
            }
            inPeak = aloop::captureMeanPeak(capFloat.data(), N, capCh);
            if (ko2Instrument && !inputRouteRamping && !rawFeedWide) {
                std::copy(ko2RecordBuf.begin(), ko2RecordBuf.end(), rawKo2Cur.begin());
                rawKo2CurLen = N;
            } else if (ko2Instrument) {
                const float* rawFrames = rawFeedWide ? capFloatWide.data() : capFloat.data();
                for (int i = 0; i < rawFeedLen; i++) {
                    float rawFin = 0.0f, rawMix = 0.0f;
                    aloop::splitCaptureFrame(rawFrames + (size_t)i * capCh, capCh, kApcInputRouteCount, inputRecGain, true, rawFin, rawMix, rawKo2Cur[(size_t)i]);
                }
                rawKo2CurLen = rawFeedLen;
            } else {
                std::fill(rawKo2Cur.begin(), rawKo2Cur.begin() + N, 0.0f);
                rawKo2CurLen = N;
            }
            g_telem.inPeak = inPeak;
            aloop::peaksOfInputs(capFloat.data(), N, capCh, g_telem.inputPeak);
            if (sequencerRuns) {
                sequencerVoices->run(beatNow, N, *g_sampler, g_synth.load(std::memory_order_acquire));
                const NoteSequencer& pattern = sequencerVoices->sequencer();
                g_telem.playMode = pattern.publishedMode();
                g_telem.patternNotes = pattern.publishedNotes();
                g_telem.patternPoints = pattern.publishedPoints();
                g_telem.patternBeat = pattern.publishedBeat();
                g_telem.patternStopped = pattern.publishedStopped();
                g_telem.patternOnsets = pattern.onsets();
                g_telem.patternDropped = pattern.dropped();
                g_telem.patternSkips = pattern.skips();
                g_telem.patternStacked = pattern.stacked();
                g_telem.patternWorstLateSamples = pattern.worstLateSamples();
            } else {
                sequencerVoices->idle();
            }
            g_sampler->renderInto(fin.data(), N, sequencerVoices->notes(), sequencerVoices->noteCount());
            drumSpace.addTo(fin.data(), drumStrip.sends(), N, mixDials.space);
            g_telem.granulatorOn = g_sampler->granulatorEnabled();
            g_telem.samplerDroppedEvents = g_sampler->droppedEvents();
            g_telem.samplerVoiceSteals = g_sampler->voiceSteals();
            g_telem.samplerVoiceCuts = g_sampler->voiceCuts();
            g_telem.samplerRefusedNotes = g_sampler->refusedNotes();
            if (g_params) {
                static float foldGain = 0.0f;
                bool anyXposeVoiceGatedNow = false;
                for (int v = 0; v < kTransposeVoices; v++) {
                    if (g_params->getBySlot(xposeGateSlot[v]) > 0.5f) { anyXposeVoiceGatedNow = true; break; }
                }
                bool shiftHeldNow = monitorFoldVal > 0.5f;
                float foldTarget = (shiftHeldNow && !anyXposeVoiceGatedNow) ? 1.0f : 0.0f;
                static float glitchFoldGain = 0.0f;
                float glitchFoldTarget = microrepeatDivVal > 0.5f ? 1.0f : 0.0f;
                double blockFoldSum = 0.0;
                if (foldGain == foldTarget && glitchFoldGain == glitchFoldTarget) {
                    const float combinedFold = std::min(1.0f, foldGain + glitchFoldGain);
                    const float keep = 1.0f - combinedFold;
                    for (int i = 0; i < N; i++) {
                        fin[i] = fin[i] * keep + prevLoopSum[i] * combinedFold;
                        loopKo2Buf[(size_t)i] = aloop::ko2LoopFeed(ko2RecordBuf[(size_t)i], foldGain);
                    }
                    blockFoldSum = (double)combinedFold * (double)N;
                } else for (int i = 0; i < N; i++) {
                    if (foldGain < foldTarget)      { foldGain += kFoldStepPerSample; if (foldGain > foldTarget) foldGain = foldTarget; }
                    else if (foldGain > foldTarget) { foldGain -= kFoldStepPerSample; if (foldGain < foldTarget) foldGain = foldTarget; }
                    if (glitchFoldGain < glitchFoldTarget)      { glitchFoldGain += kFoldStepPerSample; if (glitchFoldGain > glitchFoldTarget) glitchFoldGain = glitchFoldTarget; }
                    else if (glitchFoldGain > glitchFoldTarget) { glitchFoldGain -= kFoldStepPerSample; if (glitchFoldGain < glitchFoldTarget) glitchFoldGain = glitchFoldTarget; }
                    float combinedFold = foldGain + glitchFoldGain;
                    if (combinedFold > 1.0f) combinedFold = 1.0f;
                    blockFoldSum += (double)combinedFold;
                    fin[i] = fin[i] * (1.0f - combinedFold) + prevLoopSum[i] * combinedFold;
                    loopKo2Buf[(size_t)i] = aloop::ko2LoopFeed(ko2RecordBuf[(size_t)i], foldGain);
                }
                g_resampleFoldSum += g_prevBlockFoldSum;
                g_resampleFoldSamples += (uint64_t)N;
                g_prevBlockFoldSum = blockFoldSum;
                g_telem.resampleFoldSum = g_resampleFoldSum;
                g_telem.resampleFoldSamples = g_resampleFoldSamples;
                double chainLatencyNow = 0.0;
                if (engagedZone && *engagedZone > 0.5f) {
                    chainLatencyNow += (double)kPitchStageLatencySamples;
                    float semisNow = semisZone ? *semisZone : 0.0f;
                    if (semisNow > kPitchShiftSemisFloor || semisNow < -kPitchShiftSemisFloor) {
                        chainLatencyNow += (double)kPitchShiftLatencySamples;
                    }
                }
                g_resampleChainSum += g_prevBlockChainLatency * (double)N;
                g_resampleChainSamples += (uint64_t)N;
                g_prevBlockChainLatency = chainLatencyNow;
                g_telem.resampleChainSum = g_resampleChainSum;
                g_telem.resampleChainSamples = g_resampleChainSamples;
                if (monitorFoldFaustZone) *monitorFoldFaustZone = foldGain;
                if (glitchFoldFaustZone) *glitchFoldFaustZone = glitchFoldGain;
                {
                    float loopDirectRaw = 1.0f - std::max(std::max(foldGain, glitchFoldGain),
                                                            (anyXposeVoiceGatedNow ? 1.0f : 0.0f) * (shiftHeldNow ? 1.0f : 0.0f));
                    loopDirectGateNow = loopDirectGateNow * kLoopDirectPole + loopDirectRaw * (1.0f - kLoopDirectPole);
                }
                float sustainCmdRaw = sustainSlot >= 0 ? g_params->getBySlot(sustainSlot) : 0.0f;
                float sustainGateNow = (sustainLatchSlot >= 0 && g_params->getBySlot(sustainLatchSlot) > 0.5f) ? 1.0f : 0.0f;
                if (sustainGateFaustZone) *sustainGateFaustZone = sustainGateNow;
                g_telem.sustainCmd = sustainCmdRaw;
                g_telem.sustainGate = sustainGateNow;
                if (fxBankSlot >= 0 && g_params) g_telem.fxBank = g_params->getBySlot(fxBankSlot);
                if (quantAllBeatsSlot >= 0 && g_params) g_telem.quantAllBeats = g_params->getBySlot(quantAllBeatsSlot);
                if (keyHarmonySlot >= 0 && g_params) g_telem.keyHarmony = g_params->getBySlot(keyHarmonySlot);
                if (barsToTheDropSlot >= 0 && g_params) g_telem.barsToTheDrop = g_params->getBySlot(barsToTheDropSlot);
            }
            if (SurgeSynth* synth = g_synth.load(std::memory_order_acquire)) {
                timespec synthStartTs; clock_gettime(CLOCK_MONOTONIC, &synthStartTs);
                synth->setTempo((float)g_telem.bpm);
                synth->render(synthBuf.data(), N);
                timespec synthEndTs; clock_gettime(CLOCK_MONOTONIC, &synthEndTs);
                synthRenderNs = (double)(synthEndTs.tv_sec - synthStartTs.tv_sec) * 1e9 + (double)(synthEndTs.tv_nsec - synthStartTs.tv_nsec);
                for (int i = 0; i < N; i++) fin[i] += synthBuf[(size_t)i];
                g_telem.synthReady = true;
                g_telem.synthEngaged = synth->engaged();
                g_telem.synthThreaded = synth->threaded();
                g_telem.synthPeak = synth->peak();
                g_telem.synthVoices = synth->activeVoices();
                g_telem.synthVoiceCap = synth->voiceCap();
                g_telem.synthLoad = synth->load();
                g_telem.synthShed = synth->shedVoices();
                g_telem.synthLate = synth->lateBlocks();
                g_telem.synthDepth = synth->depth();
                g_telem.synthLeastSpareUs = synth->leastSpareUs();
                g_telem.synthHeldBack = synth->notesHeldBack();
                g_telem.synthArenaFallbacks = rtarena::fallbacks();
            }
            aloop::sumRecordTap(prevFiltOut.data(), prevKo2RecordBuf.data(), N, recordTapBuf.data());
            aloop::sumRecordTap(prevFiltOut.data(), prevLoopKo2Buf.data(), N, loopRecordBuf.data());
            const int samplerN = ko2Instrument ? aloop::recordFeedFrames(prevFiltOut.data(), N, rawKo2Prev.data(), rawKo2PrevLen, recordFeedBuf.data()) : N;
            for (int i = 0; i < samplerN; i++) {
                const float recorded = ko2Instrument ? recordFeedBuf[(size_t)i] : recordTapBuf[(size_t)i];
                if (std::fabs(recorded) >= 1.0f) g_telem.recordWouldClipSamples++;
                samplerBuf[(size_t)i] = aloop::sampleInt(aloop::softKneeOf(recorded));
            }
            g_sampler->captureBlock(samplerBuf.data(), samplerN);
            for (int i = 0; i < N; i++) samplerLiveBuf[(size_t)i] = (int32_t)(prevFiltOut[(size_t)i] * 32768.0f);
            g_sampler->feedLiveGrainSource(samplerLiveBuf.data(), N);
            if (g_usbRecorder) {
                aloop::softKneeBlock(recordTapBuf.data(), N, aloopAbsMax(recordTapBuf.data(), N), usbKnee);
                g_usbRecorder->pushBlock(recordTapBuf.data(), N);
            }
            g_telem.usbRecording = g_usbRecorder && g_usbRecorder->recording();
            g_telem.usbRecOverruns = g_usbRecorder ? g_usbRecorder->overruns() : 0;
            {
                float sidechainEnv = 0.0f;
                if (g_params) {
                    for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
                        if (g_params->getBySlot(sidechainSrcSlot[lp]) > 0.5f) {
                            float lvl = g_telem.looperLevel[lp];
                            if (lvl > sidechainEnv) sidechainEnv = lvl;
                        }
                    }
                }
                sidechainEnvNow = sidechainEnv;
            }
            auto stagePeakOf = [](const float* x, int n) { return aloopAbsMax(x, n); };
            g_telem.stageFin = stagePeakOf(fin.data(), N);
            timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            if (!g_cfg.disableCore3Lv2) {
                if (loopDirectGateNow != 1.0f) for (int i = 0; i < N; i++) loopsForCloud[(size_t)i] *= loopDirectGateNow;
                cloudStation.process(fin.data(), loopsForCloud.data(), N);
                if (fxLoaded) userFx.process(fin.data(), N);
            }
            if (mixDials.liveDrive != 0.0f || !liveDrive.resting())
                for (int done = 0; done < N; done += aloop::kStationSpan)
                    liveDrive.process(aloop::clamp01(mixDials.liveDrive), 1.0f, fin.data() + done, std::min(aloop::kStationSpan, N - done));
            g_telem.stageFinFx = stagePeakOf(fin.data(), N);
            g_telem.keysMultimode = (g_params && keysMultimodeSlot >= 0 && g_params->getBySlot(keysMultimodeSlot) > 0.5f) ? 1.0f : 0.0f;
            {
                float anyVoice = 0.0f;
                for (int v = 0; v < kTransposeVoices; v++) anyVoice += xposeGateBuf[v][0];
                if (anyVoice > 1.0f) anyVoice = 1.0f;
                g_telem.stageDryGate = std::max(0.0f, (1.0f - anyVoice) * (1.0f - g_telem.keysMultimode));
            }
            {
                LoopEngine::Inputs loopIn{ loopRecordBuf.data(), masterPhaseBuf.data(), clearAllNow, effSpeedNow,
                                           g_manualSpeedMul, masterLenNow, sidechainEnvNow, recordedBeatsNow,
                                           monitorFoldVal > 0.5f ? 1.0f : 0.0f, &volumeEffects, stripAsHeard.get(), &loopSends };
                loopIn.masterLooper = masterLooper;
                loopIn.glide = mixDials.speedGlide;
                loopIn.brake = mixDials.speedStop;
                looperDesk.adoptRestores(loopEngine, masterPhaseBuf[0]);
                armLeads.leadArms(loopEngine, ArmLeads::phasePerSampleOf(masterPhaseBuf.data(), N, (double)masterLenNow));
                loopEngine.compute(N, loopIn, engineLoopSum.data(), nullptr);
                if (loopsAtTheTop.resting()) loopsAtTheTop.pass(engineLoopSum[(size_t)N - 1]);
                else loopsAtTheTop.process(engineLoopSum.data(), engineLoopSum.data(), N);
                loopSpace->addTo(engineLoopSum.data(), loopSends, N, mixDials.space);
                recordEndOfComputedBlockMicros = recordFirstMicros > 0.0 ? recordFirstMicros + (double)(N - 1) * 1e6 / g_cfg.sampleRate : 0.0;
                looperDesk.noteMasterPhase(masterPhaseBuf[(size_t)N - 1]);
                if (g_params && !loopJournal.restorePending()) {
                    LoopJournal::Master master;
                    master.phaseSlope = nextBlockPhrase.advance;
                    master.phase = nextBlockPhrase.phase - nextBlockPhrase.advance;
                    master.phase = masterLenNow > 0.0f ? std::fmod(master.phase + (double)masterLenNow, (double)masterLenNow) : 0.0;
                    master.audioSampleCount = audioSampleCount;
                    master.heardMicros = blockOutputMicros + (double)(N - 1) * 1e6 / g_cfg.sampleRate;
                    master.masterLen = masterLenNow;
                    master.recordedBeats = g_params->getBySlot(recordedBeatsSlot, 0.0f);
                    master.recordedBpm = recordedBpmVal;
                    master.effSpeed = effSpeedNow;
                    master.manualSpeed = g_manualSpeedMul;
                    master.masterLooper = masterLooper;
                    loopJournal.afterBlock(loopEngine, master, N);
                    g_telem.loopJournals = loopJournal.stats().published;
                }
                const SamplePool& pool = samplePool();
                g_telem.poolChunks = pool.totalChunks();
                g_telem.poolFreeChunks = pool.freeChunks();
                g_telem.poolExhausted = pool.exhaustedCount();
                g_telem.poolLocked = pool.locked();
                g_telem.loopActiveLoopers = loopEngine.activeLoopers();
                g_telem.loopWholeSampleRenders = loopEngine.wholeSampleRenders();
            }
            preStage.compute(N, fins, preOuts);
            if (g_cfg.diagExtFreqTrace) {
                static timespec extTraceLastTs{};
                static bool extTraceHave = false;
                if (diagRateAllow(extTraceLastTs, extTraceHave)) {
                    fprintf(stderr, "[diag-extfreq] t=%ld.%03ld raw=%.2f anchor=%.2f zone=%.2f\n",
                            (long)extTraceLastTs.tv_sec, extTraceLastTs.tv_nsec / 1000000,
                            preStage.leadRawHz(), preStage.leadAnchorHz(), preStage.extFreqDetHz());
                }
            }
            g_telem.stagePre = stagePeakOf(preFilterOutBuf.data(), N);
            std::copy(loopSumPreBuf.begin(), loopSumPreBuf.end(), loopsForCloud.begin());
            cloudStation.duckLoops(loopSumPreBuf.data(), N);
            if (PerformanceStore* const store = g_performanceStore.load(std::memory_order_relaxed)) {
                store->captureBlock(loopEngine, g_sampler, (double)masterPhaseBuf[(size_t)N - 1], N);
                g_telem.save = store->status();
            }
            swirl.process(mixDials.swirl, mixDials.modRate, samplesPerBeat, preFilterOutBuf.data(), N);
            sourceCut.cutBeforeTheSends(mixDials.cut > 0.5f, preFilterOutBuf.data(), loopSumPreBuf.data(), loopHarmonyWetBuf.data(), N);
            dubSpace.process(preFilterOutBuf.data(), cueWetBuf.data(), N, mixDials.space);
            faustPost.shapeBesideTheMain(sourceCut.removedLive());
            faustPost.compute(N, postIns, postOuts);
            liveVolume.shapeWhatIsHeard(volumeEffects, rawFiltTap.data(), fout.data(), inputFxOut.data(), mixOnlyBuf.data(), N);
            sourceCut.giveBackToTheTake(rawFiltTap.data(), N);
            sourceCut.silence(mixOnlyBuf.data(), N);
            g_telem.stagePost = stagePeakOf(inputFxOut.data(), N);
            std::swap(prevKo2RecordBuf, ko2RecordBuf);
            std::swap(rawKo2Prev, rawKo2Cur);
            rawKo2PrevLen = rawKo2CurLen;
            if (g_params) std::swap(prevLoopKo2Buf, loopKo2Buf);
            else std::copy(loopKo2Buf.begin(), loopKo2Buf.end(), prevLoopKo2Buf.begin());
            clock_gettime(CLOCK_MONOTONIC, &t1);
            {
                double workNs = (t1.tv_sec - t0.tv_sec) * 1e9 + (t1.tv_nsec - t0.tv_nsec);
                double periodNs = (double)N / g_cfg.sampleRate * 1e9;
                double pct = periodNs > 0 ? (workNs / periodNs) * 100.0 : 0.0;
                float& slot = g_telem.coreBusyPct[g_cfg.homeFxCore & 3];
                slot = slot * 0.9f + (float)pct * 0.1f;
            }
            {
                float* const gain = audGainBlock.data();
                float* const master = masterBlock.data();
                float* const cue = cueBlock.data();
                aloop::rampGainBlock(audGainNow, g_telem.sustainGate, kAudStepPerSample, gain, N);
                aloop::mixMasterBlock(rawLoopSum.data(), loopDirectGateNow, inputFxOut.data(), mixOnlyBuf.data(), gain, master, N);
                aloop::sumBlock(fout.data(), mixOnlyBuf.data(), cue, N);
                const bool building = buildStation.active() && !g_cfg.disableCore3Lv2;
                if (building || mixPunch.active(mixDials.punch)) {
                    if (building) buildStation.process(cue, N);
                    mixPunch.process(cue, N, mixDials.punch, samplesPerBeat);
                    for (int i = 0; i < N; i++) master[i] = cue[i] * gain[i];
                }
                const float cuePeak = aloop::absPeakBlock(cue, N);
                const float masterPeak = aloop::absPeakBlock(master, N);
                aloop::softKneeBlock(master, N, masterPeak, masterKnee);
                aloop::softKneeBlock(cue, N, cuePeak, cueKnee);
                g_telem.playedSamples = masterKnee.playedSamples;
                g_telem.masterAboveKneeSamples = masterKnee.aboveKneeSamples;
                g_telem.masterWouldClipSamples = masterKnee.wouldClipSamples;
                g_telem.cueWouldClipSamples = cueKnee.wouldClipSamples;
                if (g_debugTap.recording()) {
                    for (int i = 0; i < N; i++)
                        g_debugTap.push(master[i], synthBuf[(size_t)i], rawLoopSum[(size_t)i] * loopDirectGateNow * gain[i], inputFxOut[(size_t)i] * gain[i]);
                }
                aloop::interleaveOutput(master, stereoOut ? master : cue, cue, playFloat.data(), N, playCh);
                if (otgReady && usbHostListens) {
                    const snd_pcm_sframes_t room = snd_pcm_avail_update(otgPlay);
                    mirrorFrames = room >= 0 ? mirrorPace.framesFor(N, mirrorRingFrames - (long)room) : N;
                    if (room >= 0 && mirrorPace.justOverflowed()) g_telem.mirrorLostBlocks++;
                    const float* mirrored = master;
                    if (mirrorFrames != N) {
                        aloop::stretchBlock(master, mirrorBefore, N, mirrorStretched.data(), mirrorFrames);
                        mirrored = mirrorStretched.data();
                    }
                    aloop::mirrorToInt16(mirrored, otgBuf.data(), mirrorFrames, wireCh);
                }
                mirrorBefore = master[N - 1];
                g_telem.outPeak = cuePeak;
                g_telem.masterPeak = masterPeak;
                bool playing = false;
                for (int lp = 0; lp < AudioThread::Telemetry::kLoopers && !playing; lp++) playing = g_telem.looperPlay[lp] || g_telem.looperRec[lp];
                const bool quiet = !playing && cuePeak < kReprimeQuietPeak && masterPeak < kReprimeQuietPeak &&
                                   g_telem.synthVoices == 0 && g_sampler->activeVoices() == 0;
                quietBlocks = quiet ? quietBlocks + 1 : 0;
                if (quietBlocks >= quietBlocksForReprime && reprimeAllowed && play && g_bootQuiet.load(std::memory_order_acquire)) reprimeDue = true;
            }
            if (g_telem.synthLate != tapLateSeen) {
                tapLateSeen = g_telem.synthLate;
                g_debugTap.mark(DebugTap::kLateSynth);
            }
            g_debugTap.endBlock();

            if (SurgeSynth* synth = g_synth.load(std::memory_order_acquire)) {
                timespec graphEndTs; clock_gettime(CLOCK_MONOTONIC, &graphEndTs);
                const double blockNs = (double)(graphEndTs.tv_sec - graphStartTs.tv_sec) * 1e9 + (double)(graphEndTs.tv_nsec - graphStartTs.tv_nsec);
                synth->noteGraphWork(std::max(0.0, blockNs - synthRenderNs), (double)N / g_cfg.sampleRate * 1e9);
                g_telem.synthInline = synth->inlineRender();
                g_telem.synthProbeP999Us = (float)(synth->probeP999Ns() / 1000.0);
                g_telem.synthGraphP999Us = (float)(synth->graphP999Ns() / 1000.0);
                g_telem.synthInlineFallbacks = synth->inlineFallbacks();
            }
            snd_pcm_sframes_t w = N;
            snd_pcm_sframes_t playDelayFrames = 0;
            int playFillBefore = 0;
            double writeStartMicros = 0.0;
            if (signalReportBlocks > 0) {
                for (int i = 0; i < N; i++) {
                    const float* frame = playFloat.data() + (size_t)i * playCh;
                    for (int c = 0; c < playCh; c++) {
                        float a = std::fabs(frame[c]);
                        float& pk = signalPlayPeak[c < 2 ? c : 1];
                        if (a > pk) pk = a;
                    }
                }
                if (--signalReportBlocks == 0)
                    fprintf(stderr, "[audio] first 3 s: capture peak ch1 %.4f ch2 %.4f, playback peak ch1 %.4f ch2 %.4f, xruns %llu\n",
                            signalCapPeak[0], signalCapPeak[1], signalPlayPeak[0], signalPlayPeak[1],
                            (unsigned long long)g_telem.xruns);
            }
            if (play) {
                const QueueNow playNow = queueNow(play);
                playDelayFrames = playNow.delay;
                playFillBefore = playNow.frames;
                if (playNow.running) blockClock.observe(framesTimed, playNow.micros + (double)playDelayFrames * 1e6 / g_cfg.sampleRate);
                timespec writeStartTs; clock_gettime(CLOCK_MONOTONIC, &writeStartTs);
                writeStartMicros = (double)writeStartTs.tv_sec * 1e6 + (double)writeStartTs.tv_nsec * 1e-3;
                if (playConcealed) {
                    aloop::fadeInCopy(playFloat.data(), playFloat.data(), N, playCh);
                    playConcealed = false;
                }
                const int move = duplex && !pacing.paced && playNow.running ? roundTripHold.nextMove(pacing.ring <= 2 * pacing.period && playFillBefore + N + 1 <= pacing.ring) : 0;
                const bool seamInsert = move > 0 || (duplex && pacing.paced && duplexServo.playbackInsert() > 0);
                const bool seamDrop = move < 0;
                const int writeFrames = seamDrop ? N - 1 : N;
                if (seamInsert) {
                    aloop::insertFrameSeam(playFloat.data(), playFloatWide.data(), N, playCh);
                    floatToPcm(playFloatWide.data(), playFmt, playRawWide.data(), (N + 1) * playCh);
                } else if (seamDrop) {
                    aloop::dropFrameSeam(playFloat.data(), playFloatWide.data(), writeFrames, playCh);
                    floatToPcm(playFloatWide.data(), playFmt, playRaw.data(), writeFrames * playCh);
                } else {
                    floatToPcm(playFloat.data(), playFmt, playRaw.data(), N * playCh);
                }
                g_inAlsaWait.store(true);
                w = seamInsert ? snd_pcm_writei(play, playRawWide.data(), N + 1) : snd_pcm_writei(play, playRaw.data(), writeFrames);
                g_inAlsaWait.store(false);
                timespec writeEndTs; clock_gettime(CLOCK_MONOTONIC, &writeEndTs);
                {
                    double writeMs = (writeEndTs.tv_sec - writeStartTs.tv_sec) * 1000.0 + (writeEndTs.tv_nsec - writeStartTs.tv_nsec) / 1e6;
                    writeWaitMicros = writeMs * 1000.0;
                    if (writeMs > kStallMs) g_telem.stallWritei++;
                    if (writeMs > kExpectedPeriodMs * 1.5 && diagGapAllow()) {
                        fprintf(stderr, "[diag-gap] writei ITSELF took=%.3fms (expected ~%.3fms)\n", writeMs, kExpectedPeriodMs);
                    }
                }
                if (w < 0 && g_reopenRequested.load(std::memory_order_acquire)) w = 0;
                if (w < 0) {
                    if (captureXrunLastBlock) {
                        g_telem.xrunsPlaybackFollow++;
                    } else {
                        g_telem.xruns++;
                        g_telem.xrunsPlayback++;
                    }
                    if (quietBlocks > 0) reprimeAllowed = true;
                    if (!cap) lostTime.streamBroke();
                    blockClock.restart();
                    g_debugTap.mark(DebugTap::kPlaybackXrun);
                    duplexServo.reset();
                    roundTripHold.streamBroke();
                    observeGate(lateFrames, true);
                    if (snd_pcm_recover(play, (int)w, 1) < 0) g_instrumentRoute.markFailed();
                    if (g_cfg.duplexRestart) {
                        restartDuplex();
                    } else if (g_cfg.playbackRefill) {
                        refillAfterUnderrun();
                        aloop::fadeInCopy(playFloat.data(), playFloat.data(), N, playCh);
                        floatToPcm(playFloat.data(), playFmt, playRaw.data(), N * playCh);
                        snd_pcm_writei(play, playRaw.data(), N);
                    }
                }
                if (w >= 0 && duplex) observeGate(lateFrames, false);
                if (w > 0) framesTimed += w;
            }
            std::swap(playFloat, playLast);
            sourceCut.giveBackToTheResample(rawLoopSum.data(), N);
            std::swap(prevLoopSum, rawLoopSum);
            std::swap(prevFiltOut, rawFiltTap);
            postOuts[1] = rawLoopSum.data();
            postOuts[2] = rawFiltTap.data();
            captureXrunLastBlock = false;
            if (w >= 0 && aloop::firstAudioBlockNs().load(std::memory_order_relaxed) == 0) aloop::firstAudioBlockNs().store(aloop::bootMarkNs(), std::memory_order_relaxed);

            if (duplex && r > 0 && w > 0) {
                duplexServo.observe(capBacklog, playFillBefore);
                g_telem.servoRoundTripSamples = (float)duplexServo.roundTripFrames();
                const double roundTripNow = (double)capDelayFrames + (double)playDelayFrames + (double)N;
                if (roundTripNow >= 0.0 && roundTripNow < 16384.0) {
                    if (!pacing.paced) {
                        const uint64_t gapsBefore = roundTripHold.silentGaps();
                        roundTripHold.observe(roundTripNow);
                        gapWitness.block(writeStartMicros, writeStartMicros - ((double)graphStartTs.tv_sec * 1e6 + (double)graphStartTs.tv_nsec * 1e-3), playFillBefore, roundTripNow);
                        if (roundTripHold.silentGaps() != gapsBefore) g_telem.lastGap = gapWitness.report(g_telem.audioSampleCount);
                        g_telem.lateBlocks = gapWitness.late();
                        g_telem.roundTripTargetSamples = (float)roundTripHold.target();
                        g_telem.silentGaps = roundTripHold.silentGaps();
                        g_telem.silentGapFrames = (float)roundTripHold.silentGapFrames();
                        g_telem.roundTripDroppedFrames = roundTripHold.droppedFrames();
                    }
                    if (roundTripEstSamples < 0.0) {
                        roundTripEstSamples = roundTripNow;
                        roundTripWindowSum = roundTripNow;
                        roundTripWindowBlocks = 1;
                    } else {
                        roundTripWindowSum += roundTripNow;
                        roundTripWindowBlocks++;
                        if ((double)roundTripWindowBlocks * (double)N >= 4.0 * (double)g_cfg.sampleRate) {
                            roundTripEstSamples = roundTripWindowSum / (double)roundTripWindowBlocks;
                            roundTripWindowSum = 0.0;
                            roundTripWindowBlocks = 0;
                        }
                    }
                    const int trimSamples = g_cfg.latencyTrimSamples + g_liveLatencyTrimSamples.load(std::memory_order_relaxed);
                    g_telem.alsaRoundTripSamples = (float)roundTripEstSamples;
                    g_telem.latencyTrimSamples = (float)trimSamples;
                    g_telem.latencyBiasSamples = (float)((double)N + roundTripEstSamples + (double)trimSamples);
                    static double lastLoggedRoundTrip = -1.0;
                    if (++roundTripUpdates >= 400 &&
                        (lastLoggedRoundTrip < 0.0 || std::fabs(roundTripEstSamples - lastLoggedRoundTrip) > 16.0)) {
                        lastLoggedRoundTrip = roundTripEstSamples;
                        fprintf(stderr, "[audio] measured round trip %.0f samples (%.2f ms) -- looper latency bias %.0f samples\n",
                                roundTripEstSamples, roundTripEstSamples / (g_cfg.sampleRate > 0 ? g_cfg.sampleRate : 48000) * 1000.0,
                                (double)g_telem.latencyBiasSamples);
                    }
                }
            }

            if (otgReady && usbHostListens && mirrorFrames > 0 && mirrorBackoff.shouldWrite()) {
                const snd_pcm_sframes_t ow = snd_pcm_writei(otgPlay, otgBuf.data(), mirrorFrames);
                if (ow >= 0) mirrorBackoff.wrote();
                else if (ow == -EAGAIN) mirrorBackoff.refused();
                else snd_pcm_recover(otgPlay, (int)ow, 1);
                if (ow != (snd_pcm_sframes_t)mirrorFrames) g_telem.mirrorLostBlocks++;
            }
            if (otgReady && usbHostListens) g_telem.mirrorBackingOff = mirrorBackoff.backingOff() || mirrorPace.draining();
            {
                const auto microsSince = [](double begin, clockid_t clock) { return (uint32_t)std::clamp(aloop::microsOfClock(clock) - begin, 0.0, 1e9); };
                const double graphStartMicros = (double)graphStartTs.tv_sec * 1e6 + (double)graphStartTs.tv_nsec * 1e-3;
                aloop::BlockTimes times;
                times.workMicros = microsSince(graphStartMicros + writeWaitMicros, CLOCK_MONOTONIC);
                times.cpuMicros = microsSince(cpuStartMicros, CLOCK_THREAD_CPUTIME_ID);
                times.lateMicros = soundInHandMicros > 0.0 ? (uint32_t)std::clamp(graphStartMicros - soundInHandMicros, 0.0, 1e9) : 0u;
                times.pressesWritten = (uint16_t)aloop::pressesInFlight().written();
                const uint64_t captureBreaks = g_telem.xrunsCapture, playbackBreaks = g_telem.xrunsPlayback + g_telem.xrunsPlaybackFollow;
                if (captureBreaks != captureBreaksSaid) times.mark(aloop::BlockMark::CaptureBroke);
                if (playbackBreaks != playbackBreaksSaid) times.mark(aloop::BlockMark::PlaybackBroke);
                if (g_telem.synthInlineFallbacks != synthFallbacksSaid) times.mark(aloop::BlockMark::SynthFellBack);
                captureBreaksSaid = captureBreaks;
                playbackBreaksSaid = playbackBreaks;
                synthFallbacksSaid = g_telem.synthInlineFallbacks;
                if (lostFrames > 0) times.mark(aloop::BlockMark::FramesSkipped);
                if (concealedBefore) times.mark(aloop::BlockMark::Concealed);
                if (linkDrivingLength) times.mark(aloop::BlockMark::ClockHeld);
                for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++) {
                    if (g_telem.looperRec[lp]) times.mark(aloop::BlockMark::LoopsRecording);
                    if (g_telem.looperPlay[lp]) times.mark(aloop::BlockMark::Playing);
                }
                const uint64_t blockFrame = aloop::flightFrame().load(std::memory_order_relaxed);
                const bool secondOver = blockRecord.observe(times, blockFrame);
                g_telem.longestBlocks = blockRecord.told();
                aloop::FlightRecord said = aloop::flightRecord(blockFrame, aloop::FlightKind::Block, 0);
                times.write(said.said);
                aloop::blocksInFlight().note(said);
                if (play) stateSum.addSound(playLast.data(), N * playCh);
                if (secondOver) {
                    for (int lp = 0; lp < AudioThread::Telemetry::kLoopers; lp++)
                        for (const float place : { g_telem.looperWriteIdx[lp], g_telem.looperWrapLen[lp], g_telem.looperReadPos[lp], g_telem.looperStateFlags[lp] })
                            stateSum.add((uint32_t)std::lround(place));
                    stateSum.add((uint32_t)std::lround(g_telem.masterLenSamples));
                    aloop::FlightRecord sum = aloop::flightRecord(blockFrame, aloop::FlightKind::StateSum, 0);
                    stateSum.write(sum.said);
                    aloop::blocksInFlight().note(sum);
                    if (recordFirstMicros > 0.0) {
                        const double offsetMicros = monotonicMinusRawMicros();
                        aloop::blocksInFlight().note(aloop::momentRecord(blockFrame, aloop::MomentSays::RawMicros, std::llround(recordFirstMicros - offsetMicros)));
                        aloop::blocksInFlight().note(aloop::momentRecord(blockFrame, aloop::MomentSays::MonotonicMinusRawNanos, std::llround(offsetMicros * 1000.0)));
                    }
                    stateSum.restart();
                }
            }
            publishTelemetry();
        }
        if (otgPlay) snd_pcm_close(otgPlay);
        if (cap) snd_pcm_close(cap);
        if (play) snd_pcm_close(play);
    }
#else
    while (g_running.load()) {}
#endif
    g_workerExited.store(true);
    return nullptr;
}

static void createEnginesOtherThreadsReach() {
    g_samplerOwner = std::make_unique<Sampler>();
    g_sampler = g_samplerOwner.get();
    g_codedPlayerOwner = std::make_unique<CodedKitPlayer>();
    g_sampler->setCodedPlayer(g_codedPlayerOwner.get());
    g_sequencerOwner = std::make_unique<SequencerVoices>();
}

bool AudioThread::start(const AudioConfig& cfg, ParamStore* params, LinkBridge* link) {
    cfg_ = cfg; g_cfg = cfg; g_params = params; g_link = link;
    {
        const size_t poolBytes = cfg.poolMb > 0 ? (size_t)cfg.poolMb * 1024u * 1024u : samplePoolDefaultBytes();
        samplePoolConfigure(poolBytes, cfg.memoryLocked);
        if (samplePool().totalChunks() == 0) {
            fprintf(stderr, "[audio] fatal: could not allocate the %zu MiB sample pool\n", poolBytes >> 20);
            return false;
        }
        fprintf(stderr, "[audio] sample pool %zu MiB, %u chunks of %d samples (%.1f s of audio), %s\n",
                samplePool().bytes() >> 20, samplePool().totalChunks(), SamplePool::kChunkSamples,
                (double)samplePool().totalChunks() * SamplePool::kChunkSamples / (double)cfg.sampleRate,
                "locking in the background");
        std::thread([] {
            samplePool().populate();
            aloop::bootMark(samplePool().locked() ? "sample pool locked" : "sample pool NOT locked");
        }).detach();
    }
    createEnginesOtherThreadsReach();
    publishTelemetry();
    g_running.store(true);
    g_workerExited.store(false);
    pthread_attr_t attr;
    pthread_attr_init(&attr);
    pthread_attr_setstacksize(&attr, kWorkerStackBytes);
    int rc = pthread_create(&g_worker, &attr, worker, nullptr);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        fprintf(stderr, "[audio] fatal: could not create audio thread\n");
        return false;
    }
    return true;
}

#ifndef ALOOP_HAVE_ALSA
void AudioThread::followInstrumentRoute() {}
bool AudioThread::instrumentLost() const { return false; }
#endif

namespace {
bool waitWorkerExit(int ms) {
    for (int waited = 0; waited < ms; waited += 10) {
        if (g_workerExited.load()) return true;
        struct timespec ts{0, 10000000L};
        nanosleep(&ts, nullptr);
    }
    return g_workerExited.load();
}
}

void AudioThread::stop() {
    g_running.store(false);
    if (!waitWorkerExit(2000)) {
#ifdef ALOOP_HAVE_ALSA
        if (const InstrumentPcm* act = g_instrumentRoute.active()) {
            if (act->cap) snd_pcm_drop(act->cap);
            if (act->play) snd_pcm_drop(act->play);
        }
#endif
        if (!waitWorkerExit(1000)) {
            fprintf(stderr, "[audio] worker still blocked in ALSA at stop -- exiting without it\n");
            _exit(0);
        }
    }
    pthread_join(g_worker, nullptr);
}

AudioThread::Telemetry AudioThread::snapshotTelemetryWithoutBeatMark() const {
    Telemetry t;
    uint64_t staged[kTelemetryWords];
    for (;;) {
        const uint32_t before = g_telemSeq.load(std::memory_order_acquire);
        if (before & 1u) { sched_yield(); continue; }
        for (size_t w = 0; w < kTelemetryWords; w++) staged[w] = g_telemPublished[w].load(std::memory_order_relaxed);
        std::atomic_thread_fence(std::memory_order_acquire);
        if (g_telemSeq.load(std::memory_order_relaxed) == before) break;
    }
    std::memcpy(&t, staged, sizeof t);
    if (g_sampler) {
        t.presetStores        = g_sampler->presetStoreCount();
        t.presetStoreFailures = g_sampler->presetStoreFailures();
        t.presetStoreLastUs   = g_sampler->presetStoreLastUs();
        t.presetStoreMaxBlockUs = g_sampler->presetStoreMaxBlockUs();
        t.samplerStatesFilled  = g_sampler->stateFilledMask();
        t.samplerStateSwitches = g_sampler->stateSwitchCount();
        t.samplerStateMaxUs    = g_sampler->stateMaxUs();
    }
    return t;
}

AudioThread::Telemetry AudioThread::snapshotTelemetry() const {
    Telemetry t = snapshotTelemetryWithoutBeatMark();
    if (g_link) {
        const LinkBridge::BeatMark bm = g_link->beatMarkNow();
        t.beatMarkValid    = bm.valid;
        t.beatMarkBeat     = bm.beat;
        t.beatMarkIndex    = bm.index;
        t.beatMarkMsToNext = bm.valid ? (double)(bm.nextBeatMicros - bm.nowMicros) / 1000.0 : 0.0;
        t.beatMarkLateMs   = bm.valid ? (double)(bm.nowMicros - bm.curBeatMicros) / 1000.0 : 0.0;
    }
    return t;
}
int AudioThread::blockSizeSamples() const { return cfg_.blockSize; }
int activeSampleRate() { return g_activeSampleRate.load(std::memory_order_acquire); }
Sampler* AudioThread::sampler() const { return g_sampler; }
SurgeSynth* AudioThread::synth() const { return g_synth.load(std::memory_order_acquire); }
NoteSequencer* AudioThread::sequencer() const {
    return g_sequencerOwner ? &g_sequencerOwner->sequencer() : nullptr;
}
Lv2Host* AudioThread::homeFx() const { return g_homeFx.load(std::memory_order_acquire); }

PerformanceStore* AudioThread::performances() { return g_performanceStore.load(std::memory_order_acquire); }
void AudioThread::setLatencyTrim(int samples) { g_liveLatencyTrimSamples.store(samples, std::memory_order_relaxed); }
bool AudioThread::dumpDebugTap(const char* path) { return g_debugTap.dump(path); }

}
