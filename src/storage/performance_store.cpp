#include "performance_store.h"

#include "../dsp/event_wake.h"
#include "daw_projects.h"
#include "sha256.h"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <sys/eventfd.h>
#include <sys/resource.h>
#include <sys/statvfs.h>
#include <sys/syscall.h>

namespace aloop {

namespace {

constexpr const char* kUnfinishedPrefix = ".saving-";
constexpr int kWriterNice = 10;

bool makeFolder(const std::string& path) { return mkdir(path.c_str(), 0755) == 0 || errno == EEXIST; }

bool startsWith(const std::string& text, const char* prefix) { return text.compare(0, std::strlen(prefix), prefix) == 0; }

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
    const bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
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

std::vector<std::string> namesStartingWith(const std::string& folder, const char* prefix) {
    std::vector<std::string> found;
    for (const std::string& name : folderNames(folder)) if (startsWith(name, prefix)) found.push_back(name);
    std::sort(found.begin(), found.end());
    return found;
}

void removeStartingWith(const std::string& folder, const char* prefix) {
    for (const std::string& name : namesStartingWith(folder, prefix)) removeTree(folder + "/" + name);
}

bool syncDriveThenRename(const std::string& root, const std::string& from, const std::string& to) {
    const int fd = open(root.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = syncfs(fd) == 0 && fsync(fd) == 0 && rename(from.c_str(), to.c_str()) == 0 && fsync(fd) == 0;
    close(fd);
    return ok;
}

int residentKitNamed(const std::string& name) {
    for (int k = 0; k < kResidentKits; k++) if (name == residentKitName(k)) return k;
    return -1;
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
    out += ", \"spray_cents\": " + jsonNumber(g.sprayCents) + ", \"pitch_quantize\": " + jsonNumber(g.pitchQuantize);
    out += ", \"reverse\": " + jsonNumber(g.reverse) + "}";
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
    g.reverse = numberIn(v["reverse"], g.reverse, GranularDials::kReverseOfTheGrainSet, 1.0f);
    return s;
}

uint64_t bankBytes(const Sampler::Bank& bank) {
    uint64_t bytes = clipFileBytes(bank.chrom);
    for (const Sampler::Clip& d : bank.drum) bytes += clipFileBytes(d) + (d.strokes ? strokesFileBytes(*d.strokes) : 0);
    return bytes;
}

void addClipToDigest(Sha256& digest, const Sampler::Clip& clip) {
    const uint8_t loaded = clip.loaded ? 1 : 0;
    digest.add(&loaded, 1);
    if (!clip.loaded) return;
    const uint8_t length[4] = { (uint8_t)clip.len, (uint8_t)(clip.len >> 8), (uint8_t)(clip.len >> 16), (uint8_t)(clip.len >> 24) };
    digest.add(length, sizeof length);
    int16_t run[1024];
    uint8_t bytes[sizeof run];
    for (int done = 0; done < clip.len;) {
        const int n = std::min(clip.len - done, (int)(sizeof run / sizeof run[0]));
        clip.track.copyRange(clip.origin + done, n, run);
        for (int i = 0; i < n; i++) {
            const uint16_t whole = (uint16_t)run[i];
            bytes[2 * i] = (uint8_t)whole;
            bytes[2 * i + 1] = (uint8_t)(whole >> 8);
        }
        digest.add(bytes, (size_t)n * 2);
        done += n;
    }
}

}

static std::string strokesJson(const Strokes& s, const std::string& file) {
    std::string lengths, strengths, levels;
    for (int r = 0; r < s.recordings(); r++) lengths += (r ? ", " : "") + std::to_string(s.len[r]);
    for (int i = 0; i < s.strengths; i++) strengths += (i ? ", " : "") + std::to_string(s.strength[i]);
    for (int i = 0; i < s.levels; i++) levels += (i ? ", [" : "[") + std::to_string(s.level[i].strength) + ", " + jsonNumber(s.level[i].db) + "]";
    return ", \"strokes\": {\"file\": \"" + file + "\", \"lengths\": [" + lengths + "], \"strengths\": [" + strengths + "], \"levels\": [" + levels + "]}";
}

static void addStrokesToDigest(Sha256& digest, const Strokes& s) {
    const std::string shape = strokesJson(s, "");
    digest.add(shape.data(), shape.size());
    int16_t run[1024];
    const int frames = s.recordedFrames();
    for (int done = 0; done < frames;) {
        const int n = std::min(frames - done, (int)(sizeof run / sizeof run[0]));
        s.track.copyRange(done, n, run);
        digest.add(run, (size_t)n * sizeof run[0]);
        done += n;
    }
}

static bool strokesFrom(const JsonValue& entry, Strokes& s) {
    const std::vector<JsonValue>&lengths = entry["lengths"].items, &strengths = entry["strengths"].items, &levels = entry["levels"].items;
    if (strengths.empty() || lengths.size() > (size_t)Strokes::kMostRecordings || levels.size() > (size_t)Strokes::kMostLevels) return false;
    s.strengths = (int)strengths.size();
    s.hits = (int)(lengths.size() / strengths.size());
    if (!s.shapeFits() || lengths.size() != (size_t)s.recordings()) return false;
    int at = 0;
    for (int r = 0; r < s.recordings(); r++) {
        s.from[r] = at;
        s.len[r] = (int)numberIn(lengths[(size_t)r], 0.0f, 0.0f, (float)Sampler::DRUM_MAX);
        at += s.len[r];
    }
    for (int i = 0; i < s.strengths; i++) s.strength[i] = (int)numberIn(strengths[(size_t)i], 0.0f, 0.0f, 127.0f);
    for (const JsonValue& l : levels) {
        if (l.items.size() != 2) return false;
        s.level[s.levels++] = StrokeLevel{ (int)numberIn(l.items[0], 0.0f, 0.0f, 127.0f), numberIn(l.items[1], 0.0f, -120.0f, 20.0f) };
    }
    return s.settle();
}

const Strokes* StrokeShelf::read(const std::string& folder, const JsonValue& entry, int sampleRate) {
    Strokes read;
    const std::string& file = entry["file"].str;
    if (!plainFileName(file) || !strokesFrom(entry, read)) return nullptr;
    const int written = read.recordedFrames();
    Sampler::Clip whole;
    whole.track.reserve(&samplePool(), read.recordings() * Sampler::DRUM_MAX);
    if (!readClip(folder + "/" + file, sampleRate, 1.0f, whole)) return nullptr;
    const double stretched = (double)whole.len / (double)written;
    for (int r = 0; r < read.recordings(); r++) {
        const int end = (int)std::lround((read.from[r] + read.len[r]) * stretched);
        read.from[r] = (int)std::lround(read.from[r] * stretched);
        read.len[r] = std::min(end, whole.len) - read.from[r];
    }
    read.track.swap(whole.track);
    Sha256 digest;
    addStrokesToDigest(digest, read);
    Strokes& kept = m_kept[digest.hex()];
    if (kept.levels == 0) {
        kept.strengths = read.strengths;
        kept.hits = read.hits;
        std::copy_n(read.from, Strokes::kMostRecordings, kept.from);
        std::copy_n(read.len, Strokes::kMostRecordings, kept.len);
        std::copy_n(read.strength, Strokes::kMostStrengths, kept.strength);
        std::copy_n(read.level, Strokes::kMostLevels, kept.level);
        kept.levels = read.levels;
        kept.track.swap(read.track);
        kept.settle();
    }
    return &kept;
}

std::string bankDigest(const Sampler::Bank& bank) {
    Sha256 digest;
    addClipToDigest(digest, bank.chrom);
    for (const Sampler::Clip& d : bank.drum) {
        addClipToDigest(digest, d);
        if (d.strokes) addStrokesToDigest(digest, *d.strokes);
    }
    return digest.hex();
}

bool SharedClips::read(const std::string& name, int sampleRate, float gain, Sampler::Clip& out) {
    if (m_folder.empty() || !plainFileName(name)) return false;
    const std::string key = name + "@" + jsonNumber(gain);
    const auto known = m_read.find(key);
    if (known != m_read.end()) {
        out.shareFrom(*known->second);
        return out.loaded;
    }
    if (!readClip(m_folder + "/" + name, sampleRate, gain, out)) return false;
    m_read[key] = &out;
    return true;
}

bool readKit(const std::string& folder, int sampleRate, Sampler::Bank& bank, SamplerSound& sound, SharedClips* clips, StrokeShelf* strokes) {
    bank.clear();
    std::string text;
    JsonValue kit;
    if (!readTextFile(folder + "/kit.json", text) || !JsonValue::parse(text, kit)) return false;
    auto clip = [&](const JsonValue& entry, Sampler::Clip& out) {
        const float gain = numberIn(entry["gain"], 1.0f, 0.0f, 4.0f);
        if (entry["clip"].kind == JsonValue::Kind::String) return clips && clips->read(entry["clip"].str, sampleRate, gain, out);
        const std::string& name = entry["file"].str;
        return plainFileName(name) && readClip(folder + "/" + name, sampleRate, gain, out);
    };
    if (kit["keys"].isObject() && !clip(kit["keys"], bank.chrom)) return false;
    for (const auto& [slot, entry] : kit["slots"].fields) {
        const int key = atoi(slot.c_str());
        if (key < 0 || key >= Sampler::NUM_DRUM || !clip(entry, bank.drum[key])) return false;
        if (!strokes || !entry["strokes"].isObject()) continue;
        const bool shared = entry["clip"].kind == JsonValue::Kind::String;
        bank.drum[key].strokes = strokes->read(shared ? clips->folder() : folder, entry["strokes"], sampleRate);
        if (!bank.drum[key].strokes) fprintf(stderr, "[kits] %s: key %d plays without its strokes\n", folder.c_str(), key);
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
    : m_mountPoint(std::move(mountPoint)), m_sampleRate(sampleRate), m_snapshot(std::make_unique<Snapshot>()), m_kitFolders(std::move(kitFolders)),
      m_kitWatch(m_kitFolders) {
    for (FactoryKit& k : m_kits) k.bank.reserve(&samplePool());
    for (Sampler::Bank& b : m_residentKits) b.reserve(&samplePool());
    for (LoopEngine::StoredTake& t : m_snapshot->take) t.track.reserve(&samplePool(), LoopEngine::kMaxLen);
    m_snapshot->live.reserve(&samplePool());
    for (Sampler::Bank& b : m_snapshot->state) b.reserve(&samplePool());
    for (Sampler::Clip& d : m_snapshot->drum) d.track.reserve(&samplePool(), Sampler::DRUM_MAX);
    m_wakeFd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    m_worker = std::thread([this] { workerLoop(); });
}

PerformanceStore::~PerformanceStore() {
    signalWorker(kStopRequested);
    if (m_worker.joinable()) m_worker.join();
    if (m_wakeFd >= 0) close(m_wakeFd);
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
    m_settleFramesLeft = kLongestSettleSeconds * m_sampleRate;
    m_progress.start(0);
    m_state.store(PerformanceSave::Capturing, std::memory_order_release);
    return true;
}

bool PerformanceStore::beginCapture(const LoopEngine& loops, double masterPhase) {
    if (m_settleFramesLeft > 0)
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++)
            if (loops.takeState(lp) == LoopEngine::TakeState::Settling) return false;
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
        m_snapshot->hasTake[lp] = loops.takeState(lp) == LoopEngine::TakeState::Settled && loops.chunksHeld(lp) > 0;
        if (m_snapshot->hasTake[lp]) loops.describeTake(lp, masterPhase, m_snapshot->take[lp]);
    }
    return true;
}

void PerformanceStore::requestKitsOnceAudioRuns(int frames) {
    if (m_kitDelayFrames >= m_sampleRate) return;
    m_kitDelayFrames += frames;
    if (m_kitDelayFrames >= m_sampleRate && !m_kitFolders.empty()) signalWorker(kKitsRequested);
}

void PerformanceStore::lookForKits() {
    std::string root = m_kitWatch.firstMatch();
    if (root.empty()) {
        m_kitWatch.arm();
        root = m_kitWatch.firstMatch();
    }
    if (root.empty()) return;
    m_kitsWanted = false;
    m_kitWatch.stop();
    readKits(root);
}

std::string residentKitName(int kit) {
    return kit < kFactoryKits ? kFactoryKitNames[kit] : numbered("kit-%02d", kFirstKitNumber + kit - kFactoryKits);
}

const Sampler::Bank* PerformanceStore::shelfKit(ShelfPlace p) const {
    const int k = residentKitOf(p);
    return k >= 0 && (kitsReady() >> k & 1u) ? &m_residentKits[k] : nullptr;
}

bool PerformanceStore::readResidentKit(const std::string& root, int k) {
    const std::string folder = root + "/" + residentKitName(k);
    if (!readKit(folder, m_sampleRate, m_residentKits[k], m_residentSounds[k], nullptr, &m_strokes)) {
        m_residentKits[k].clear();
        fprintf(stderr, "[kits] %s could not be read at %d Hz; its place stays empty\n", folder.c_str(), m_sampleRate);
        return false;
    }
    m_kitDigests[k] = bankDigest(m_residentKits[k]);
    if (k < kFactoryKits) {
        m_kits[k].sound = m_residentSounds[k];
        m_kits[k].bank.shareFrom(m_residentKits[k]);
    }
    m_kitsReady.fetch_or(1u << k, std::memory_order_release);
    return true;
}

void PerformanceStore::readKits(const std::string& root) {
    for (int k = 0; k < kFactoryKits; k++) readResidentKit(root, k);
    for (int number = kFirstKitNumber; kitOfNumber(number).there(); number++) {
        const ShelfPlace p = kitOfNumber(number);
        const int k = residentKitOf(p);
        const bool shipped = access((root + "/" + residentKitName(k) + "/kit.json").c_str(), F_OK) == 0;
        if (shipped && readResidentKit(root, k)) soundShelf().offerKit(p);
    }
}

void PerformanceStore::captureBlock(const LoopEngine& loops, const Sampler* sampler, double masterPhase, int frames) {
    requestKitsOnceAudioRuns(frames);
    if (state() != PerformanceSave::Capturing) return;
    Snapshot& snap = *m_snapshot;
    if (m_step < 0) {
        if (!beginCapture(loops, masterPhase)) {
            m_settleFramesLeft -= frames;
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
    wakeEventFd(m_wakeFd);
}

void PerformanceStore::waitForWork() {
    std::vector<pollfd> sources{ pollfd{ m_wakeFd, POLLIN, 0 } };
    if (m_kitsWanted) m_kitWatch.addTo(sources);
    const int limitMs = m_wakeFd < 0 ? FolderWatch::kWaitWithoutWatchMs : m_kitsWanted ? m_kitWatch.waitLimitMs() : -1;
    poll(sources.data(), (nfds_t)sources.size(), limitMs);
    uint64_t wakes = 0;
    while (m_wakeFd >= 0 && read(m_wakeFd, &wakes, sizeof wakes) > 0) {}
    m_kitWatch.drain();
}

void PerformanceStore::workerLoop() {
    setpriority(PRIO_PROCESS, (id_t)syscall(SYS_gettid), kWriterNice);
    for (;;) {
        const uint32_t signal = m_workerSignal.exchange(0, std::memory_order_acq_rel);
        if (signal & kStopRequested) return;
        if (signal == 0) {
            if (m_kitsWanted) lookForKits();
            waitForWork();
            continue;
        }
        if (signal & kWriteRequested) {
            const bool ok = writePerformance();
            m_snapshot->clear();
            m_plan = ClipPlan{};
            listSaved();
            m_state.store(ok ? PerformanceSave::Done : PerformanceSave::Failed, std::memory_order_release);
        }
        if (signal & kKitsRequested) m_kitsWanted = !m_kitFolders.empty();
        if (signal & kReleaseRequested) {
            m_snapshot->clear();
            m_load.store(PerformanceLoad::Idle, std::memory_order_release);
        }
        if (signal & (kListRequested | kLoadRequested)) listSaved();
        if (signal & kLoadRequested) {
            const std::string folder = folderOnButton(m_requestedButton);
            const bool ok = !folder.empty() && readPerformance(folder);
            if (!ok) m_snapshot->clear();
            m_load.store(ok ? PerformanceLoad::Ready : PerformanceLoad::Failed, std::memory_order_release);
        }
        if (signal & kRemoveRequested) {
            removeFolder();
            m_removing.store(false, std::memory_order_release);
        }
        if (signal & kRestoreRequested) {
            restoreFolder();
            m_removing.store(false, std::memory_order_release);
        }
    }
}

void PerformanceStore::removeFolder() {
    listSaved();
    const std::string folder = folderOnButton(m_requestedButton);
    const std::string root = performancesRoot();
    if (!folder.empty()) {
        removeStartingWith(root, kRemovedPrefix);
        const std::string name = folder.substr(folder.find_last_of('/') + 1);
        if (rename(folder.c_str(), (root + "/" + kRemovedPrefix + name).c_str()) == 0) syncFolder(root);
    }
    listSaved();
}

void PerformanceStore::restoreFolder() {
    const std::string root = performancesRoot();
    const std::vector<std::string> removed = namesStartingWith(root, kRemovedPrefix);
    if (!removed.empty()) {
        const std::string& newest = removed.back();
        const std::string name = newest.substr(std::strlen(kRemovedPrefix));
        if (plainFileName(name) && rename((root + "/" + newest).c_str(), (root + "/" + name).c_str()) == 0) syncFolder(root);
    }
    listSaved();
}

void PerformanceStore::refreshList() { signalWorker(kListRequested); }

void PerformanceStore::listSaved() {
    const bool mounted = driveMounted();
    m_saved = mounted ? listPerformances(m_mountPoint) : std::vector<SavedPerformance>{};
    m_removedHeld.store(mounted && !namesStartingWith(performancesRoot(), kRemovedPrefix).empty(), std::memory_order_release);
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

bool PerformanceStore::restoreRemoved() {
    if (busy() || !canRestoreRemoved()) return false;
    m_removing.store(true, std::memory_order_release);
    signalWorker(kRestoreRequested);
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

double PerformanceStore::framesToPhraseTop(const PhrasePosition& phrase, int frames) const {
    if (!(phrase.length > (double)(kLongestFadeFrames + 2 * frames)) || !(phrase.advance > 0.0)) return -1.0;
    double at = std::fmod(phrase.phase, phrase.length);
    if (at < 0.0) at += phrase.length;
    return (at == 0.0 ? 0.0 : phrase.length - at) / phrase.advance;
}

AdoptStep PerformanceStore::adoptBlock(LoopEngine& loops, Sampler* sampler, int frames) {
    return adoptBlock(loops, sampler, frames, PhrasePosition{});
}

AdoptStep PerformanceStore::adoptBlock(LoopEngine& loops, Sampler* sampler, int frames, const PhrasePosition& phrase) {
    if (loadState() != PerformanceLoad::Fading) return AdoptStep::None;
    const double toTop = framesToPhraseTop(phrase, frames);
    if (toTop < 0.0) {
        if (m_fadeFrames == 0 && sampler) sampler->fadeOutAll();
        const bool silent = m_fadeFrames > 0 && loops.silent() && (!sampler || sampler->activeVoices() == 0);
        if (!silent && m_fadeFrames < kLongestFadeFrames) {
            m_fadeFrames += frames;
            return AdoptStep::Fading;
        }
        m_adoptedAtFrame = 0;
        return finishAdoption(loops, sampler);
    }
    if (m_fadeFrames == 0 && (toTop < (double)kLongestFadeFrames || toTop >= (double)(kLongestFadeFrames + frames))) return AdoptStep::None;
    if (m_fadeFrames == 0 && sampler) sampler->fadeOutAll();
    if (toTop >= (double)frames) {
        m_fadeFrames += frames;
        return AdoptStep::Fading;
    }
    m_adoptedAtFrame = (int)std::ceil(toTop);
    return finishAdoption(loops, sampler);
}

AdoptStep PerformanceStore::finishAdoption(LoopEngine& loops, Sampler* sampler) {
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
    take.wlen = length;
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
    const JsonValue& ride = entry["fader_line"];
    if (ride["at"].kind == JsonValue::Kind::Number)
        c.balance.ride[(size_t)lp] = LoopRide{ (float)ride["at"].number(), (float)ride["volume"].number(), (float)ride["top"].number(), ride["joined"].boolean() };
    return true;
}

static constexpr const char* kLanesFile = "moves.json";
static constexpr size_t kMaxLanesBytes = 32u << 20;

bool PerformanceStore::readPattern(const std::string& folder, int pattern) {
    std::string bytes;
    const std::string path = folder + "/pattern.bin";
    if (access(path.c_str(), F_OK) != 0) return true;
    return readTextFile(path, bytes, kMaxPatternBytes)
        && aloop::readPattern(reinterpret_cast<const uint8_t*>(bytes.data()), bytes.size(), m_snapshot->controls.patterns[(size_t)pattern]);
}

bool PerformanceStore::readBank(const std::string& folder, Sampler::Bank& bank, SamplerSound& sound, SharedClips& clips) {
    std::string text;
    JsonValue kit;
    if (!readTextFile(folder + "/kit.json", text) || !JsonValue::parse(text, kit)) return false;
    if (kit["factory"].kind != JsonValue::Kind::String) return readKit(folder, m_sampleRate, bank, sound, &clips, &m_strokes);
    const int k = residentKitNamed(kit["factory"].str);
    const std::string& digest = kit["sha256"].str;
    if (k < 0 || digest.size() != 64) return false;
    sound = soundFrom(kit["sound"], sound.envelopes);
    if ((m_kitsReady.load(std::memory_order_acquire) >> k & 1u) && m_kitDigests[k] == digest) {
        bank.shareFrom(m_residentKits[k]);
        return true;
    }
    SamplerSound copySound = sound;
    if (readKit(factoryCopyFolder(k, digest), m_sampleRate, bank, copySound, nullptr, &m_strokes) && bankDigest(bank) == digest) return true;
    bank.clear();
    fprintf(stderr, "[performance] factory kit %s %s is neither resident nor kept on the drive\n", residentKitName(k).c_str(), digest.c_str());
    return false;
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
    std::string lanes;
    const std::string lanesPath = folder + "/loops/" + kLanesFile;
    if (access(lanesPath.c_str(), F_OK) == 0 && !(readTextFile(lanesPath, lanes, kMaxLanesBytes) && movesFrom(lanes, LoopEngine::kLoopers, c.moves))) return false;
    c.balance.allLoops = (float)manifest["all_loops_volume"].number(LoopBalance::kUnknown);
    if (!c.balance.known()) c.balance = LoopBalance{};
    if (c.loops && (c.masterLen < 1 || c.bpm <= 1.0 || c.beats < 1.0)) return false;
    SharedClips clips(folder + "/" + kClipsFolder);
    if (!readBank(folder + "/sampler/current", m_snapshot->live, c.sound, clips)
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
        if (content.hasState && !(readBank(slot, m_snapshot->state[b], content.sound, clips) && readPattern(slot, b))) return false;
        if (content.drumKey < 0) continue;
        Sampler::Clip& drum = m_snapshot->drum[b];
        const JsonValue& drumClip = entry["drum_clip"];
        const bool drumRead = drumClip.kind == JsonValue::Kind::String ? clips.read(drumClip.str, m_sampleRate, 1.0f, drum)
                                                                       : readClip(slot + "/drum.wav", m_sampleRate, 1.0f, drum);
        if (!drumRead) return false;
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

PerformanceStore::ClipIdentity PerformanceStore::identityOf(const Sampler::Clip& clip) {
    ClipIdentity id;
    id.origin = clip.origin;
    id.len = clip.len;
    if (!clip.loaded || clip.len <= 0) return id;
    const int first = clip.origin >> ClipTrack::kChunkShift, last = (clip.origin + clip.len - 1) >> ClipTrack::kChunkShift;
    for (int slot = first; slot <= last; slot++) id.chunks.push_back(clip.track.chunkAt(slot));
    return id;
}

void PerformanceStore::ClipPlan::name(const Sampler::Clip& clip, const std::string& wanted) {
    if (clip.strokes && strokes.emplace(clip.strokes, "strokes-" + wanted).second) bytes += strokesFileBytes(*clip.strokes);
    if (!names.emplace(identityOf(clip), wanted).second) return;
    files.emplace_back(&clip, wanted);
    bytes += clipFileBytes(clip);
}

std::string PerformanceStore::ClipPlan::nameOf(const Sampler::Clip& clip) const {
    const auto found = names.find(identityOf(clip));
    return found == names.end() ? std::string() : found->second;
}

std::string PerformanceStore::factoryCopyFolder(int kit, const std::string& digest) const {
    return performancesRoot() + "/" + kFactoryCopiesFolder + "/" + residentKitName(kit) + "-" + digest.substr(0, kFactoryCopyDigestChars);
}

int PerformanceStore::factoryKitOf(const Sampler::Bank& bank) const {
    auto same = [](const Sampler::Clip& a, const Sampler::Clip& b) {
        if (a.loaded != b.loaded) return false;
        if (!a.loaded) return true;
        const ClipIdentity x = identityOf(a), y = identityOf(b);
        return !(x < y) && !(y < x);
    };
    const uint32_t ready = m_kitsReady.load(std::memory_order_acquire);
    for (int k = 0; k < kResidentKits; k++) {
        const Sampler::Bank& kit = m_residentKits[k];
        if (!(ready >> k & 1u) || kit.empty() || !same(bank.chrom, kit.chrom)) continue;
        bool all = true;
        for (int d = 0; all && d < Sampler::NUM_DRUM; d++) all = same(bank.drum[d], kit.drum[d]);
        if (all) return k;
    }
    return -1;
}

bool PerformanceStore::factoryCopyIntact(int kit) {
    if (m_factoryCopiesIntact >> kit & 1u) return true;
    const std::string folder = factoryCopyFolder(kit, m_kitDigests[kit]);
    if (access((folder + "/kit.json").c_str(), F_OK) != 0) return false;
    Sampler::Bank copy;
    copy.reserve(&samplePool());
    SamplerSound sound;
    if (readKit(folder, m_sampleRate, copy, sound, nullptr, &m_strokes) && bankDigest(copy) == m_kitDigests[kit]) {
        m_factoryCopiesIntact |= 1u << kit;
        return true;
    }
    removeTree(folder);
    return false;
}

std::string PerformanceStore::ClipPlan::strokesOf(const Sampler::Clip& clip) const {
    const auto found = strokes.find(clip.strokes);
    return found == strokes.end() ? std::string() : strokesJson(*clip.strokes, found->second);
}

void PerformanceStore::planClips() {
    const Snapshot& snap = *m_snapshot;
    m_plan = ClipPlan{};
    auto planBank = [&](const Sampler::Bank& bank, const std::string& label) {
        const int factory = factoryKitOf(bank);
        if (factory >= 0) {
            if (!(m_plan.factoryCopiesMissing >> factory & 1u) && !factoryCopyIntact(factory)) {
                m_plan.factoryCopiesMissing |= 1u << factory;
                m_plan.bytes += bankBytes(m_residentKits[factory]);
            }
            return factory;
        }
        if (bank.chrom.loaded) m_plan.name(bank.chrom, label + "-keys.wav");
        for (int k = 0; k < Sampler::NUM_DRUM; k++)
            if (bank.drum[k].loaded) m_plan.name(bank.drum[k], label + numbered("-drum-%02d.wav", k));
        return -1;
    };
    m_plan.factoryOfLive = planBank(snap.live, "current");
    for (int b = 0; b < kPerformanceButtons; b++) {
        const ButtonContent& content = snap.controls.button[b];
        m_plan.factoryOfState[b] = content.hasState ? planBank(snap.state[b], numbered("slot-%02d", b)) : -1;
        if (snap.drum[b].loaded && content.drumKey >= 0) m_plan.name(snap.drum[b], numbered("slot-%02d-stored-drum.wav", b));
    }
}

uint64_t PerformanceStore::bytesToWrite() const {
    const Snapshot& snap = *m_snapshot;
    uint64_t bytes = m_plan.bytes;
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
        play.render(out);
        if (!out.finish()) return false;
        std::string takeName = name;
        if (!play.playsAsRecorded()) {
            takeName = numbered("looper%02d-take.wav", lp);
            const uint32_t frames = storedFrames(take);
            WavWriter raw(folder + "/" + takeName, m_sampleRate, true, frames, &m_progress);
            copyTrack(take.track, 0, (int)frames, raw);
            if (!raw.finish()) return false;
        }
        const uint32_t bit = 1u << lp;
        manifest += names.empty() ? "\n" : ",\n";
        manifest += "    {\"looper\": " + std::to_string(lp) + ", \"file\": \"" + name + "\", \"take\": \"" + takeName + "\"";
        manifest += std::string(", \"playing\": ") + (controls.playing & bit ? "true" : "false");
        manifest += std::string(", \"sidechain\": ") + (controls.sidechain & bit ? "true" : "false");
        manifest += ", \"volume\": " + jsonNumber(controls.volume[lp]) + ", \"length\": " + jsonNumber(take.wlen);
        const LoopRide& ride = controls.balance.ride[(size_t)lp];
        if (controls.balance.known()) manifest += ", \"fader_line\": {\"at\": " + jsonNumber(ride.at) + ", \"volume\": " + jsonNumber(ride.volume) + ", \"top\": " + jsonNumber(ride.top)
                  + ", \"joined\": " + (ride.joined ? "true" : "false") + "}";
        manifest += ", \"press_phase\": " + jsonNumber(take.rsm) + ", \"turn_offset\": " + jsonNumber(take.coff);
        manifest += ", \"position_at_top\": " + jsonNumber(take.rposAtTop) + ", \"tempo_scale\": " + jsonNumber(take.s);
        manifest += ", \"punch_speed\": " + jsonNumber(take.v) + ", \"latency_bias\": " + jsonNumber(take.latencyBias) + "}";
        names.push_back(name);
    }
    manifest += names.empty() ? "],\n" : "\n  ],\n";
    if (!names.empty()) writeDawProjects(folder, names, m_sampleRate);
    return controls.moves.empty() || writeTextFile(folder + "/" + kLanesFile, movesJson(controls.moves));
}

bool PerformanceStore::writeClips(const std::string& folder) {
    if (m_plan.files.empty()) return true;
    if (!makeFolder(folder)) return false;
    for (const auto& [clip, name] : m_plan.files)
        if (!writeClip(folder + "/" + name, *clip, m_sampleRate, m_progress)) return false;
    for (const auto& [strokes, name] : m_plan.strokes)
        if (!writeStrokes(folder + "/" + name, *strokes, m_sampleRate, m_progress)) return false;
    return true;
}

bool PerformanceStore::writeKitClips(const std::string& folder, const Sampler::Bank& bank, const SamplerSound& sound) {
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
        std::string strokes;
        if (bank.drum[k].strokes) {
            if (!writeStrokes(folder + "/strokes-" + name, *bank.drum[k].strokes, m_sampleRate, m_progress)) return false;
            strokes = strokesJson(*bank.drum[k].strokes, "strokes-" + name);
        }
        kit += std::string(first ? "\n" : ",\n") + "    \"" + std::to_string(k) + "\": {\"file\": \"" + name + "\", \"gain\": 1" + strokes + "}";
        first = false;
    }
    kit += std::string(first ? "" : "\n  ") + "},\n  \"sound\": " + soundJson(sound) + "\n}\n";
    return writeTextFile(folder + "/kit.json", kit);
}

bool PerformanceStore::writeFactoryCopies() {
    for (int k = 0; k < kResidentKits; k++) {
        if (!(m_plan.factoryCopiesMissing >> k & 1u)) continue;
        const std::string folder = factoryCopyFolder(k, m_kitDigests[k]);
        removeTree(folder);
        if (!makeFolder(performancesRoot() + "/" + kFactoryCopiesFolder) || !makeFolder(folder)
            || !writeKitClips(folder, m_residentKits[k], m_residentSounds[k])) return false;
    }
    return true;
}

bool PerformanceStore::writeKit(const std::string& folder, const Sampler::Bank& bank, int factory, const SamplerSound& sound, int pattern) {
    if (!makeFolder(folder)) return false;
    const std::vector<NotePattern>& patterns = m_snapshot->controls.patterns;
    if (pattern < (int)patterns.size() && !patterns[(size_t)pattern].empty()) {
        std::string bytes(kMaxPatternBytes, '\0');
        bytes.resize(writePattern(patterns[(size_t)pattern], reinterpret_cast<uint8_t*>(&bytes[0]), bytes.size()));
        if (!writeTextFile(folder + "/pattern.bin", bytes)) return false;
    }
    std::string kit = "{\n  \"sample_rate\": " + std::to_string(m_sampleRate) + ",\n  \"base_note\": " + std::to_string((int)Sampler::BASE_NOTE) + ",\n";
    if (factory >= 0) {
        kit += "  \"factory\": \"" + residentKitName(factory) + "\",\n  \"sha256\": \"" + m_kitDigests[factory] + "\",\n";
        return writeTextFile(folder + "/kit.json", kit + "  \"sound\": " + soundJson(sound) + "\n}\n");
    }
    if (bank.chrom.loaded)
        kit += "  \"keys\": {\"clip\": \"" + m_plan.nameOf(bank.chrom) + "\", \"root_note\": " + std::to_string((int)Sampler::ROOT_NOTE) + ", \"gain\": 1},\n";
    kit += "  \"slots\": {";
    bool first = true;
    for (int k = 0; k < Sampler::NUM_DRUM; k++) {
        if (!bank.drum[k].loaded) continue;
        kit += std::string(first ? "\n" : ",\n") + "    \"" + std::to_string(k) + "\": {\"clip\": \"" + m_plan.nameOf(bank.drum[k]) + "\", \"gain\": 1" + m_plan.strokesOf(bank.drum[k]) + "}";
        first = false;
    }
    kit += std::string(first ? "" : "\n  ") + "},\n  \"sound\": " + soundJson(sound) + "\n}\n";
    return writeTextFile(folder + "/kit.json", kit);
}

std::string PerformanceStore::manifestHead(long order, int button) const {
    const PerformanceControls& c = m_snapshot->controls;
    return "{\n  \"format\": " + std::to_string(kManifestFormat) + ",\n  \"order\": " + std::to_string(order) + ",\n  \"button\": " + std::to_string(button)
         + ",\n  \"sample_rate\": " + std::to_string(m_sampleRate) + ",\n  \"tempo_bpm\": " + jsonNumber(c.bpm)
         + ",\n  \"beats\": " + jsonNumber(c.beats) + ",\n  \"master_length\": " + std::to_string(c.masterLen)
         + (c.balance.known() ? ",\n  \"all_loops_volume\": " + jsonNumber(c.balance.allLoops) : std::string()) + ",\n";
}

bool PerformanceStore::writePerformance() {
    const Snapshot& snap = *m_snapshot;
    if (snap.empty() || !driveMounted()) return false;
    planClips();
    const uint64_t bytes = bytesToWrite();
    if (!driveHasHeadroom(bytes)) return false;
    m_progress.start(bytes);

    const std::string root = performancesRoot();
    if (!makeFolder(root)) return false;
    removeStartingWith(root, kUnfinishedPrefix);
    const std::vector<SavedPerformance> saved = listPerformances(m_mountPoint);
    const long order = saved.empty() ? 1 : saved.front().order + 1;
    const std::string name = timeStamp() + numbered("-%04d", (int)order);
    const std::string unfinished = root + "/" + kUnfinishedPrefix + name;

    std::string manifest = manifestHead(order, buttonForNewPerformance(saved));
    const std::string loops = unfinished + "/loops", samplers = unfinished + "/sampler";
    bool ok = makeFolder(unfinished) && makeFolder(loops) && makeFolder(samplers)
           && writeLoops(loops, manifest) && writeClips(unfinished + "/" + kClipsFolder) && writeFactoryCopies()
           && writeKit(samplers + "/current", snap.live, m_plan.factoryOfLive, snap.controls.sound, PerformanceControls::kCurrentPattern);
    manifest += "  \"buttons\": [";
    bool first = true;
    for (int b = 0; ok && b < kPerformanceButtons; b++) {
        const ButtonContent& content = snap.controls.button[b];
        if (content.hasState) ok = writeKit(samplers + "/" + numbered("slot-%02d", b), snap.state[b], m_plan.factoryOfState[b], content.sound, b);
        const bool hasDrum = snap.drum[b].loaded && content.drumKey >= 0;
        if (!content.hasState && !content.hasArrangement && !hasDrum) continue;
        manifest += std::string(first ? "\n" : ",\n") + "    {\"button\": " + std::to_string(b);
        manifest += std::string(", \"state\": ") + (content.hasState ? "true" : "false");
        if (content.hasArrangement) manifest += ", \"arrangement\": " + std::to_string(content.arrangement);
        if (hasDrum) manifest += ", \"drum_key\": " + std::to_string(content.drumKey) + ", \"drum_clip\": \"" + m_plan.nameOf(snap.drum[b]) + "\"";
        manifest += "}";
        first = false;
    }
    manifest += first ? "]\n}\n" : "\n  ]\n}\n";
    ok = ok && writeTextFile(unfinished + "/performance.json", manifest) && syncDriveThenRename(root, unfinished, root + "/" + name);
    if (!ok) {
        fprintf(stderr, "[performance] save failed: %s\n", strerror(errno));
        removeTree(unfinished);
        return false;
    }
    m_factoryCopiesIntact |= m_plan.factoryCopiesMissing;
    removeStartingWith(root, kRemovedPrefix);
    m_removedHeld.store(false, std::memory_order_release);
    return true;
}

}
