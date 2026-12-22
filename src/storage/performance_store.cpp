#include "performance_store.h"

#include "daw_projects.h"

#include <glob.h>
#include <algorithm>
#include <cstdio>
#include <ctime>
#include <linux/futex.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>

namespace aloop {

namespace {

constexpr const char* kUnfinishedPrefix = ".saving-";
constexpr int kWriterNice = 10;

static_assert(sizeof(std::atomic<uint32_t>) == sizeof(uint32_t) && std::atomic<uint32_t>::is_always_lock_free,
              "the worker signal doubles as a futex word");

uint32_t* futexWord(std::atomic<uint32_t>& word) { return reinterpret_cast<uint32_t*>(&word); }

void sleepWhileUnchanged(std::atomic<uint32_t>& word, uint32_t seen, bool atMostOneSecond) {
    const timespec second{ 1, 0 };
    syscall(SYS_futex, futexWord(word), FUTEX_WAIT_PRIVATE, seen, atMostOneSecond ? &second : nullptr, nullptr, 0);
}

void wakeOneSleeper(std::atomic<uint32_t>& word) {
    syscall(SYS_futex, futexWord(word), FUTEX_WAKE_PRIVATE, 1, nullptr, nullptr, 0);
}

bool makeFolder(const std::string& path) { return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST; }

std::string numbered(const char* format, int number) {
    char name[48];
    snprintf(name, sizeof name, format, number);
    return name;
}

std::string timeStamp() {
    const time_t t = time(nullptr);
    struct tm tmv {};
    gmtime_r(&t, &tmv);
    char stamp[64];
    strftime(stamp, sizeof stamp, "%Y%m%d-%H%M%S", &tmv);
    return stamp;
}

bool writeTextFile(const std::string& path, const std::string& text) {
    FILE* f = fopen(path.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fflush(f) == 0 && fsync(fileno(f)) == 0 && ok;
    return fclose(f) == 0 && ok;
}

std::vector<std::string> folderNames(const std::string& path) {
    std::vector<std::string> names;
    DIR* d = opendir(path.c_str());
    if (!d) return names;
    while (const dirent* e = readdir(d)) names.push_back(e->d_name);
    closedir(d);
    return names;
}

std::string soundJson(const SamplerSound& s) {
    const Sampler::Envelopes& e = s.envelopes;
    std::string out = "{\"envelopes\": [";
    const float envelope[] = { e.ampAttackMs, e.ampDecayMs, e.ampSustain, e.ampReleaseMs,
                               e.filterAttackMs, e.filterDecayMs, e.filterSustain, e.filterReleaseMs };
    for (int i = 0; i < 8; i++) out += (i ? ", " : "") + jsonNumber(envelope[i]);
    out += "], \"dials\": [";
    for (int i = 0; i < kSoundDials; i++) out += (i ? ", " : "") + jsonNumber(s.dials[i]);
    out += "], \"dials_touched\": [";
    for (int i = 0; i < kSoundDials; i++) out += std::string(i ? ", " : "") + (s.granular.dialTouched[i] ? "true" : "false");
    const GranularDials& g = s.granular;
    out += "], \"granulator\": " + std::string(s.granulator ? "true" : "false");
    out += ", \"scan_rate\": " + jsonNumber(g.scanRate) + ", \"freeze\": " + jsonNumber(g.freeze);
    out += ", \"transpose_cents\": " + jsonNumber(g.transposeCents) + ", \"density_hz\": " + jsonNumber(g.densityHz);
    out += ", \"spray_cents\": " + jsonNumber(g.sprayCents) + ", \"pitch_quantize\": " + jsonNumber(g.pitchQuantize) + "}";
    return out;
}

float numberIn(const JsonValue& v, float fallback, float lo, float hi) { return std::clamp((float)v.number(fallback), lo, hi); }

SamplerSound soundFrom(const JsonValue& v, const Sampler::Envelopes& usual) {
    SamplerSound s;
    s.envelopes = usual;
    if (!v.isObject()) return s;
    Sampler::Envelopes& e = s.envelopes;
    float* const envelope[] = { &e.ampAttackMs, &e.ampDecayMs, &e.ampSustain, &e.ampReleaseMs,
                                &e.filterAttackMs, &e.filterDecayMs, &e.filterSustain, &e.filterReleaseMs };
    const std::vector<JsonValue>& saved = v["envelopes"].items;
    for (size_t i = 0; i < 8 && i < saved.size(); i++) *envelope[i] = (float)saved[i].number(*envelope[i]);
    const std::vector<JsonValue>& dials = v["dials"].items;
    const std::vector<JsonValue>& touched = v["dials_touched"].items;
    for (size_t i = 0; i < (size_t)kSoundDials; i++) {
        if (i < dials.size()) s.dials[i] = numberIn(dials[i], 0.0f, 0.0f, 1.0f);
        if (i < touched.size()) s.granular.dialTouched[i] = touched[i].boolean();
    }
    GranularDials& g = s.granular;
    s.granulator = v["granulator"].boolean();
    g.scanRate = numberIn(v["scan_rate"], g.scanRate, 0.0f, 8.0f);
    g.freeze = numberIn(v["freeze"], g.freeze, 0.0f, 1.0f);
    g.transposeCents = numberIn(v["transpose_cents"], g.transposeCents, -2400.0f, 2400.0f);
    g.densityHz = numberIn(v["density_hz"], g.densityHz, 0.5f, 200.0f);
    g.sprayCents = numberIn(v["spray_cents"], g.sprayCents, 0.0f, 1200.0f);
    g.pitchQuantize = (int)numberIn(v["pitch_quantize"], (float)g.pitchQuantize, 0.0f, (float)Sampler::kGrainPitchQuantizeCount - 1.0f);
    return s;
}

uint64_t bankBytes(const Sampler::Bank& bank) {
    uint64_t bytes = clipFileBytes(bank.chrom);
    for (const Sampler::Clip& d : bank.drum) bytes += clipFileBytes(d);
    return bytes;
}

}

bool readKit(const std::string& folder, int sampleRate, Sampler::Bank& bank, SamplerSound& sound) {
    bank.clear();
    std::string text;
    JsonValue kit;
    if (!readTextFile(folder + "/kit.json", text) || !JsonValue::parse(text, kit)) return false;
    auto clip = [&](const JsonValue& entry, Sampler::Clip& out) {
        const std::string& name = entry["file"].str;
        return plainFileName(name) && readClip(folder + "/" + name, sampleRate, numberIn(entry["gain"], 1.0f, 0.0f, 4.0f), out);
    };
    if (kit["keys"].isObject() && !clip(kit["keys"], bank.chrom)) return false;
    for (const auto& [slot, entry] : kit["slots"].fields) {
        const int key = atoi(slot.c_str());
        if (key < 0 || key >= Sampler::NUM_DRUM || !clip(entry, bank.drum[key])) return false;
    }
    sound = soundFrom(kit["sound"], sound.envelopes);
    return true;
}

std::vector<SavedPerformance> listPerformances(const std::string& mountPoint) {
    std::vector<SavedPerformance> saved;
    const std::string root = mountPoint + "/" + kPerformancesFolder;
    for (const std::string& name : folderNames(root)) {
        if (!plainFileName(name)) continue;
        std::string text;
        JsonValue manifest;
        if (!readTextFile(root + "/" + name + "/performance.json", text) || !JsonValue::parse(text, manifest)) continue;
        saved.push_back(SavedPerformance{ root + "/" + name, (long)manifest["order"].number(), (int)manifest["button"].number(-1) });
    }
    std::sort(saved.begin(), saved.end(), [](const SavedPerformance& a, const SavedPerformance& b) {
        return a.order != b.order ? a.order > b.order : a.folder > b.folder;
    });
    return saved;
}

int buttonForNewPerformance(const std::vector<SavedPerformance>& saved) {
    long newest[kPerformanceButtons];
    std::fill_n(newest, kPerformanceButtons, -1L);
    for (const SavedPerformance& p : saved)
        if (p.button >= 0 && p.button < kPerformanceButtons) newest[p.button] = std::max(newest[p.button], p.order);
    return (int)(std::min_element(newest, newest + kPerformanceButtons) - newest);
}

void PerformanceStore::Snapshot::clear() {
    for (LoopEngine::StoredTake& t : take) t.track.clear();
    std::fill_n(hasTake, LoopEngine::kLoopers, false);
    live.clear();
    for (Sampler::Bank& b : state) b.clear();
    for (Sampler::Clip& d : drum) d.clear();
}

bool PerformanceStore::Snapshot::empty() const {
    if (!live.empty()) return false;
    for (const bool has : hasTake) if (has) return false;
    for (int b = 0; b < kPerformanceButtons; b++) if (buttonHasAudio(b)) return false;
    return true;
}

PerformanceStore::PerformanceStore(std::string mountPoint, int sampleRate, std::vector<std::string> kitFolders)
    : m_mountPoint(std::move(mountPoint)), m_sampleRate(sampleRate), m_snapshot(std::make_unique<Snapshot>()), m_kitFolders(std::move(kitFolders)) {
    for (FactoryKit& k : m_kits) k.bank.reserve(&samplePool());
    for (LoopEngine::StoredTake& t : m_snapshot->take) t.track.reserve(&samplePool(), LoopEngine::kMaxLen);
    m_snapshot->live.reserve(&samplePool());
    for (Sampler::Bank& b : m_snapshot->state) b.reserve(&samplePool());
    for (Sampler::Clip& d : m_snapshot->drum) d.track.reserve(&samplePool(), Sampler::DRUM_MAX);
    m_worker = std::thread([this] { workerLoop(); });
}

PerformanceStore::~PerformanceStore() {
    signalWorker(kStopRequested);
    if (m_worker.joinable()) m_worker.join();
}

bool PerformanceStore::save(const PerformanceControls& controls) {
    if (busy()) return false;
    m_attempts.fetch_add(1, std::memory_order_relaxed);
    if (!driveMounted()) {
        m_state.store(PerformanceSave::Failed, std::memory_order_release);
        return false;
    }
    m_snapshot->controls = controls;
    m_step = -1;
    m_settleFramesLeft = kLongestSettleFrames;
    m_progress.start(0);
    m_state.store(PerformanceSave::Capturing, std::memory_order_release);
    return true;
}

bool PerformanceStore::beginCapture(const LoopEngine& loops, double masterPhase) {
    if (m_settleFramesLeft > 0)
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++)
            if (loops.takeState(lp) == LoopEngine::TakeState::Settling) return false;
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
        m_snapshot->hasTake[lp] = loops.takeState(lp) == LoopEngine::TakeState::Settled;
        if (m_snapshot->hasTake[lp]) loops.describeTake(lp, masterPhase, m_snapshot->take[lp]);
    }
    return true;
}

void PerformanceStore::requestKitsOnceAudioRuns() {
    if (m_kitDelayFrames >= kKitDelayFrames) return;
    m_kitDelayFrames += LoopEngine::kSteadyBlock / 2;
    if (m_kitDelayFrames >= kKitDelayFrames && !m_kitFolders.empty()) signalWorker(kKitsRequested);
}

void PerformanceStore::searchKits() {
    m_kitSearchesLeft--;
    for (const std::string& pattern : m_kitFolders) {
        glob_t found{};
        std::string root;
        if (glob(pattern.c_str(), GLOB_ONLYDIR, nullptr, &found) == 0 && found.gl_pathc > 0) root = found.gl_pathv[0];
        globfree(&found);
        if (root.empty()) continue;
        m_kitSearchesLeft = 0;
        for (int k = 0; k < kFactoryKits; k++) {
            FactoryKit& kit = m_kits[k];
            if (readKit(root + "/" + kFactoryKitNames[k], m_sampleRate, kit.bank, kit.sound)) {
                m_kitsReady.fetch_or(1u << k, std::memory_order_release);
            } else {
                kit.bank.clear();
                fprintf(stderr, "[kits] %s/%s could not be read at %d Hz; its button stays empty\n", root.c_str(), kFactoryKitNames[k], m_sampleRate);
            }
        }
        return;
    }
}

void PerformanceStore::captureBlock(const LoopEngine& loops, const Sampler* sampler, double masterPhase) {
    requestKitsOnceAudioRuns();
    if (state() != PerformanceSave::Capturing) return;
    Snapshot& snap = *m_snapshot;
    if (m_step < 0) {
        if (!beginCapture(loops, masterPhase)) {
            m_settleFramesLeft -= LoopEngine::kSteadyBlock / 2;
            return;
        }
        m_step = 0;
    }
    if (m_step < kShareLiveStep) {
        while (m_step < kShareLiveStep && !snap.hasTake[m_step]) m_step++;
        if (m_step < kShareLiveStep) {
            snap.hasTake[m_step] = loops.shareTake(m_step, snap.take[m_step]);
            m_step++;
            return;
        }
    }
    if (sampler && m_step < kShareStatesStep) sampler->shareLiveBank(snap.live);
    else if (sampler && m_step < kShareDrumsStep) sampler->shareStateBank(m_step - kShareStatesStep, snap.state[m_step - kShareStatesStep]);
    else if (sampler) for (int b = 0; b < kPerformanceButtons; b++) sampler->shareStoredDrum(b, snap.drum[b]);
    if (sampler && m_step++ < kShareDrumsStep) return;
    m_state.store(PerformanceSave::Writing, std::memory_order_release);
    signalWorker(kWriteRequested);
}

void PerformanceStore::signalWorker(uint32_t flag) {
    m_workerSignal.fetch_or(flag, std::memory_order_release);
    wakeOneSleeper(m_workerSignal);
}

void PerformanceStore::workerLoop() {
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), kWriterNice);
    for (;;) {
        const uint32_t signal = m_workerSignal.load(std::memory_order_acquire);
        if (signal == 0) {
            if (m_kitSearchesLeft > 0) searchKits();
            sleepWhileUnchanged(m_workerSignal, 0, m_kitSearchesLeft > 0);
            continue;
        }
        if (signal & kStopRequested) return;
        m_workerSignal.fetch_and(~signal, std::memory_order_acq_rel);
        if (signal & kWriteRequested) {
            const bool ok = writePerformance();
            m_snapshot->clear();
            listSaved();
            m_state.store(ok ? PerformanceSave::Done : PerformanceSave::Failed, std::memory_order_release);
        }
        if (signal & kKitsRequested) m_kitSearchesLeft = kKitSearches;
        if (signal & kReleaseRequested) {
            m_snapshot->clear();
            m_load.store(PerformanceLoad::Idle, std::memory_order_release);
        }
        if (signal & (kListRequested | kLoadRequested | kRemoveRequested)) listSaved();
        if (signal & kLoadRequested) {
            const std::string folder = folderOnButton(m_requestedButton);
            const bool ok = !folder.empty() && readPerformance(folder);
            if (!ok) m_snapshot->clear();
            m_load.store(ok ? PerformanceLoad::Ready : PerformanceLoad::Failed, std::memory_order_release);
        }
        if (signal & kRemoveRequested) {
            const std::string folder = folderOnButton(m_requestedButton);
            const std::string root = m_mountPoint + "/" + kPerformancesFolder;
            const std::string doomed = root + "/" + kUnfinishedPrefix + "removed";
            if (!folder.empty() && removeTree(doomed) && rename(folder.c_str(), doomed.c_str()) == 0) {
                syncFolder(root);
                removeTree(doomed);
                syncFolder(root);
            }
            listSaved();
            m_removing.store(false, std::memory_order_release);
        }
    }
}

void PerformanceStore::refreshList() { signalWorker(kListRequested); }

void PerformanceStore::listSaved() {
    m_saved = driveMounted() ? listPerformances(m_mountPoint) : std::vector<SavedPerformance>{};
    uint32_t buttons = 0;
    for (const SavedPerformance& p : m_saved)
        if (p.button >= 0 && p.button < kPerformanceButtons) buttons |= 1u << p.button;
    m_savedButtons.store(buttons, std::memory_order_release);
}

std::string PerformanceStore::folderOnButton(int button) const {
    for (const SavedPerformance& p : m_saved) if (p.button == button) return p.folder;
    return "";
}

bool PerformanceStore::load(int button) {
    if (busy()) return false;
    m_requestedButton = button;
    m_load.store(PerformanceLoad::Reading, std::memory_order_release);
    signalWorker(kLoadRequested);
    return true;
}

bool PerformanceStore::remove(int button) {
    if (busy()) return false;
    m_requestedButton = button;
    m_removing.store(true, std::memory_order_release);
    signalWorker(kRemoveRequested);
    return true;
}

void PerformanceStore::acknowledgeFailedLoad() {
    PerformanceLoad failed = PerformanceLoad::Failed;
    m_load.compare_exchange_strong(failed, PerformanceLoad::Idle, std::memory_order_acq_rel);
}

void PerformanceStore::adopt(const LooperParamSlots& slots) {
    m_looperSlots = slots;
    m_fadeFrames = 0;
    m_load.store(PerformanceLoad::Fading, std::memory_order_release);
}

AdoptStep PerformanceStore::adoptBlock(LoopEngine& loops, Sampler* sampler, int frames) {
    if (loadState() != PerformanceLoad::Fading) return AdoptStep::None;
    if (m_fadeFrames == 0 && sampler) sampler->fadeOutAll();
    const bool silent = m_fadeFrames > 0 && loops.silent() && (!sampler || sampler->activeVoices() == 0);
    if (!silent && m_fadeFrames < kLongestFadeFrames) {
        m_fadeFrames += frames;
        return AdoptStep::Fading;
    }
    Snapshot& snap = *m_snapshot;
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) loops.adoptTake(lp, snap.take[lp]);
    uint32_t states = 0;
    for (int b = 0; b < kPerformanceButtons; b++) if (snap.controls.button[b].hasState) states |= 1u << b;
    if (sampler) sampler->adoptPerformance(snap.live, snap.state, states, snap.drum);
    return AdoptStep::Adopted;
}

void PerformanceStore::releaseAdopted() {
    m_load.store(PerformanceLoad::Adopted, std::memory_order_release);
    signalWorker(kReleaseRequested);
}

bool PerformanceStore::readTake(const std::string& folder, const JsonValue& entry) {
    const int lp = (int)entry["looper"].number(-1);
    const std::string& name = entry["take"].str;
    const double length = entry["length"].number();
    if (lp < 0 || lp >= LoopEngine::kLoopers || !plainFileName(name) || !(length >= 1.0 && length <= (double)LoopEngine::kMaxLen)) return false;
    LoopEngine::StoredTake& take = m_snapshot->take[lp];
    take.wlen = std::floor(length);
    take.rsm = entry["press_phase"].number();
    take.coff = entry["turn_offset"].number() + entry["latency_bias"].number();
    take.latencyBias = 0.0f;
    take.rposAtTop = entry["position_at_top"].number();
    take.s = std::clamp(entry["tempo_scale"].number(1.0), 0.05, 20.0);
    take.v = std::clamp(entry["punch_speed"].number(1.0), 0.1, 10.0);

    WavReader in(folder + "/" + name);
    const int wrap = (int)take.wlen;
    if (!in.ok() || !in.floats() || in.sampleRate() != m_sampleRate || in.frames() > (uint32_t)LoopEngine::kMaxLen || (int)in.frames() < wrap) return false;
    if (!in.readInto(take.track, 1.0f)) return false;
    const int tailEnd = wrap + LoopEngine::kSeam + 3;
    if ((int)in.frames() <= tailEnd && name == entry["file"].str)
        for (int i = wrap; i <= std::min(tailEnd, LoopEngine::kMaxLen - 1); i++)
            if (!take.track.write(i, take.track.read((i - wrap) % wrap))) return false;
    take.tailEnd = name == entry["file"].str ? std::min(tailEnd, LoopEngine::kMaxLen - 1) : (int)in.frames() - 1;

    const uint32_t bit = 1u << lp;
    PerformanceControls& c = m_snapshot->controls;
    m_snapshot->hasTake[lp] = true;
    c.loops |= bit;
    if (entry["playing"].boolean()) c.playing |= bit;
    if (entry["sidechain"].boolean()) c.sidechain |= bit;
    c.volume[lp] = numberIn(entry["volume"], 1.0f, 0.0f, 1.0f);
    return true;
}

bool PerformanceStore::readPattern(const std::string& folder, int pattern) {
    std::string bytes;
    const std::string path = folder + "/pattern.bin";
    if (access(path.c_str(), F_OK) != 0) return true;
    return readTextFile(path, bytes, kMaxPatternBytes)
        && aloop::readPattern(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), m_snapshot->controls.patterns[(size_t)pattern]);
}

bool PerformanceStore::readPerformance(const std::string& folder) {
    m_snapshot->clear();
    PerformanceControls& c = m_snapshot->controls;
    c = PerformanceControls{};
    c.patterns.resize(kPerformanceButtons + 1);
    for (NotePattern& p : c.patterns) resetPattern(p);
    std::string text;
    JsonValue manifest;
    if (!readTextFile(folder + "/performance.json", text) || !JsonValue::parse(text, manifest)) return false;
    if ((int)manifest["sample_rate"].number() != m_sampleRate) return false;
    c.bpm = std::clamp(manifest["tempo_bpm"].number(), 0.0, 999.0);
    c.beats = std::clamp(manifest["beats"].number(), 0.0, 128.0);
    c.masterLen = (long)std::clamp(manifest["master_length"].number(), 0.0, (double)LoopEngine::kMaxLen);
    for (const JsonValue& entry : manifest["loops"].items) if (!readTake(folder + "/loops", entry)) return false;
    if (c.loops && (c.masterLen < 1 || c.bpm <= 1.0 || c.beats < 1.0)) return false;
    if (!readKit(folder + "/sampler/current", m_sampleRate, m_snapshot->live, c.sound)
        || !readPattern(folder + "/sampler/current", PerformanceControls::kCurrentPattern)) return false;
    for (const JsonValue& entry : manifest["buttons"].items) {
        const int b = (int)entry["button"].number(-1);
        if (b < 0 || b >= kPerformanceButtons) return false;
        ButtonContent& content = c.button[b];
        const std::string slot = folder + "/sampler/" + numbered("slot-%02d", b);
        content.hasState = entry["state"].boolean();
        content.hasArrangement = entry["arrangement"].kind == JsonValue::Kind::Number;
        content.arrangement = (uint32_t)std::clamp(entry["arrangement"].number(), 0.0, 1048575.0);
        content.drumKey = content.hasState ? -1 : (int)std::clamp(entry["drum_key"].number(-1), -1.0, (double)Sampler::NUM_DRUM - 1.0);
        if (content.hasState && !(readKit(slot, m_sampleRate, m_snapshot->state[b], content.sound) && readPattern(slot, b))) return false;
        if (content.drumKey >= 0 && !readClip(slot + "/drum.wav", m_sampleRate, 1.0f, m_snapshot->drum[b])) return false;
    }
    return true;
}

bool PerformanceStore::driveMounted() const {
    struct stat self {}, parent {};
    return stat(m_mountPoint.c_str(), &self) == 0 && stat((m_mountPoint + "/..").c_str(), &parent) == 0 && self.st_dev != parent.st_dev;
}

bool PerformanceStore::driveHasHeadroom(uint64_t bytesNeeded) const {
    struct statvfs sv {};
    if (statvfs(m_mountPoint.c_str(), &sv) != 0) return false;
    const uint64_t total = (uint64_t)sv.f_blocks * (uint64_t)sv.f_frsize;
    const uint64_t available = (uint64_t)sv.f_bavail * (uint64_t)sv.f_frsize;
    const uint64_t used = total > available ? total - available : 0;
    return used + bytesNeeded <= total / 2;
}

uint64_t PerformanceStore::bytesToWrite() const {
    const Snapshot& snap = *m_snapshot;
    uint64_t bytes = bankBytes(snap.live);
    for (int b = 0; b < kPerformanceButtons; b++) bytes += bankBytes(snap.state[b]) + clipFileBytes(snap.drum[b]);
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
        if (!snap.hasTake[lp]) continue;
        const TakeRenderer play(snap.take[lp]);
        bytes += kWavHeaderBytes + 4ull * play.frames();
        if (!play.playsAsRecorded()) bytes += kWavHeaderBytes + 4ull * storedFrames(snap.take[lp]);
    }
    return bytes;
}

bool PerformanceStore::writeLoops(const std::string& folder, std::string& manifest) {
    const Snapshot& snap = *m_snapshot;
    const PerformanceControls& controls = snap.controls;
    std::vector<std::string> names;
    manifest += "  \"loops\": [";
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
        if (!snap.hasTake[lp]) continue;
        const LoopEngine::StoredTake& take = snap.take[lp];
        const TakeRenderer play(take);
        const std::string name = numbered("looper%02d.wav", lp);
        WavWriter out(folder + "/" + name, m_sampleRate, true, play.frames(), &m_progress);
        for (uint32_t i = 0; i < play.frames(); i++) out.put(play.at(i));
        if (!out.finish()) return false;
        std::string takeName = name;
        if (!play.playsAsRecorded()) {
            takeName = numbered("looper%02d-take.wav", lp);
            const uint32_t frames = storedFrames(take);
            WavWriter raw(folder + "/" + takeName, m_sampleRate, true, frames, &m_progress);
            for (uint32_t i = 0; i < frames; i++) raw.put(take.track.read((int)i));
            if (!raw.finish()) return false;
        }
        const uint32_t bit = 1u << lp;
        manifest += names.empty() ? "\n" : ",\n";
        manifest += "    {\"looper\": " + std::to_string(lp) + ", \"file\": \"" + name + "\", \"take\": \"" + takeName + "\"";
        manifest += std::string(", \"playing\": ") + (controls.playing & bit ? "true" : "false");
        manifest += std::string(", \"sidechain\": ") + (controls.sidechain & bit ? "true" : "false");
        manifest += ", \"volume\": " + jsonNumber(controls.volume[lp]) + ", \"length\": " + jsonNumber(take.wlen);
        manifest += ", \"press_phase\": " + jsonNumber(take.rsm) + ", \"turn_offset\": " + jsonNumber(take.coff);
        manifest += ", \"position_at_top\": " + jsonNumber(take.rposAtTop) + ", \"tempo_scale\": " + jsonNumber(take.s);
        manifest += ", \"punch_speed\": " + jsonNumber(take.v) + ", \"latency_bias\": " + jsonNumber(take.latencyBias) + "}";
        names.push_back(name);
    }
    manifest += names.empty() ? "],\n" : "\n  ],\n";
    if (!names.empty()) writeDawProjects(folder, names, m_sampleRate);
    return true;
}

bool PerformanceStore::writeKit(const std::string& folder, const Sampler::Bank& bank, const SamplerSound& sound, int pattern) {
    if (!makeFolder(folder)) return false;
    const std::vector<NotePattern>& patterns = m_snapshot->controls.patterns;
    if (pattern < (int)patterns.size() && !patterns[(size_t)pattern].empty()) {
        std::string bytes(kMaxPatternBytes, '\0');
        bytes.resize(writePattern(patterns[(size_t)pattern], reinterpret_cast<uint8_t*>(&bytes[0]), bytes.size()));
        if (!writeTextFile(folder + "/pattern.bin", bytes)) return false;
    }
    std::string kit = "{\n  \"sample_rate\": " + std::to_string(m_sampleRate) + ",\n  \"base_note\": " + std::to_string((int)Sampler::BASE_NOTE) + ",\n";
    if (bank.chrom.loaded) {
        if (!writeClip(folder + "/keys.wav", bank.chrom, m_sampleRate, m_progress)) return false;
        kit += "  \"keys\": {\"file\": \"keys.wav\", \"root_note\": " + std::to_string((int)Sampler::ROOT_NOTE) + ", \"gain\": 1},\n";
    }
    kit += "  \"slots\": {";
    bool first = true;
    for (int k = 0; k < Sampler::NUM_DRUM; k++) {
        if (!bank.drum[k].loaded) continue;
        const std::string name = numbered("drum-%02d.wav", k);
        if (!writeClip(folder + "/" + name, bank.drum[k], m_sampleRate, m_progress)) return false;
        kit += std::string(first ? "\n" : ",\n") + "    \"" + std::to_string(k) + "\": {\"file\": \"" + name + "\", \"gain\": 1}";
        first = false;
    }
    kit += std::string(first ? "" : "\n  ") + "},\n  \"sound\": " + soundJson(sound) + "\n}\n";
    return writeTextFile(folder + "/kit.json", kit) && syncFolder(folder);
}

std::string PerformanceStore::manifestHead(long order, int button) const {
    const PerformanceControls& c = m_snapshot->controls;
    return "{\n  \"format\": 1,\n  \"order\": " + std::to_string(order) + ",\n  \"button\": " + std::to_string(button)
         + ",\n  \"sample_rate\": " + std::to_string(m_sampleRate) + ",\n  \"tempo_bpm\": " + jsonNumber(c.bpm)
         + ",\n  \"beats\": " + jsonNumber(c.beats) + ",\n  \"master_length\": " + std::to_string(c.masterLen) + ",\n";
}

bool PerformanceStore::writePerformance() {
    const Snapshot& snap = *m_snapshot;
    if (snap.empty()) return false;
    const uint64_t bytes = bytesToWrite();
    if (!driveMounted() || !driveHasHeadroom(bytes)) return false;
    m_progress.start(bytes);

    const std::string root = m_mountPoint + "/" + kPerformancesFolder;
    if (!makeFolder(root)) return false;
    for (const std::string& name : folderNames(root))
        if (name.compare(0, std::strlen(kUnfinishedPrefix), kUnfinishedPrefix) == 0) removeTree(root + "/" + name);
    const std::vector<SavedPerformance> saved = listPerformances(m_mountPoint);
    const long order = saved.empty() ? 1 : saved.front().order + 1;
    const std::string name = timeStamp() + numbered("-%04d", (int)order);
    const std::string unfinished = root + "/" + kUnfinishedPrefix + name;

    std::string manifest = manifestHead(order, buttonForNewPerformance(saved));
    const std::string loops = unfinished + "/loops", samplers = unfinished + "/sampler";
    bool ok = makeFolder(unfinished) && makeFolder(loops) && makeFolder(samplers)
           && writeLoops(loops, manifest) && syncFolder(loops)
           && writeKit(samplers + "/current", snap.live, snap.controls.sound, PerformanceControls::kCurrentPattern);
    manifest += "  \"buttons\": [";
    bool first = true;
    for (int b = 0; ok && b < kPerformanceButtons; b++) {
        const ButtonContent& content = snap.controls.button[b];
        const std::string slot = samplers + "/" + numbered("slot-%02d", b);
        if (content.hasState) ok = writeKit(slot, snap.state[b], content.sound, b);
        const bool hasDrum = snap.drum[b].loaded && content.drumKey >= 0;
        if (ok && hasDrum) ok = makeFolder(slot) && writeClip(slot + "/drum.wav", snap.drum[b], m_sampleRate, m_progress) && syncFolder(slot);
        if (!content.hasState && !content.hasArrangement && !hasDrum) continue;
        manifest += std::string(first ? "\n" : ",\n") + "    {\"button\": " + std::to_string(b);
        manifest += std::string(", \"state\": ") + (content.hasState ? "true" : "false");
        if (content.hasArrangement) manifest += ", \"arrangement\": " + std::to_string(content.arrangement);
        if (hasDrum) manifest += ", \"drum_key\": " + std::to_string(content.drumKey);
        manifest += "}";
        first = false;
    }
    manifest += first ? "]\n}\n" : "\n  ]\n}\n";
    ok = ok && writeTextFile(unfinished + "/performance.json", manifest) && syncFolder(samplers) && syncFolder(unfinished)
            && rename(unfinished.c_str(), (root + "/" + name).c_str()) == 0 && syncFolder(root);
    if (!ok) {
        fprintf(stderr, "[performance] save failed: %s\n", strerror(errno));
        removeTree(unfinished);
    }
    return ok;
}

}
