#include "loop_journal.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdarg>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <dirent.h>
#include <limits>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <sys/mman.h>
#include <sys/wait.h>
#include <thread>
#include <tuple>
#include <unistd.h>
#include <vector>

using namespace aloop;

namespace {

constexpr int kBlock = 128;
constexpr int kRate = 48000;
constexpr double kMasterLen = 24000.0;
constexpr int kScriptBlocks = 3200;
constexpr int kRestoreBlocks = 760;
constexpr int64_t kGapFrames = 4801;
constexpr int kReferenceBlocks = kScriptBlocks + kRestoreBlocks + 80;
constexpr int64_t kReferenceSamples = (int64_t)kReferenceBlocks * kBlock;
constexpr int kWatched = 8;
constexpr int64_t kInputPeriod = 8388593;
constexpr size_t kPoolBytes = (size_t)512 * SamplePool::kChunkSamples * sizeof(float);
constexpr int kVarispeedLooper = 3;
constexpr int64_t kVarispeedSource = 4000000;
constexpr int kVarispeedLength = 9000;
constexpr int64_t kPacedNanosPerBlock = (int64_t)kBlock * 1000000000LL / kRate / 8;
constexpr int kNaivePublishBlocks = 32;
constexpr int kChainBlocks = 640;
constexpr int64_t kNoBoundary = std::numeric_limits<int64_t>::max();

int failures = 0;
std::string g_dir;
bool g_liveJournalReads = true;
bool g_cutTrials = true;

void expect(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what.c_str());
    if (!ok) failures++;
}

std::string format(const char* f, ...) __attribute__((format(printf, 1, 2)));
std::string format(const char* f, ...) {
    char line[512];
    va_list args;
    va_start(args, f);
    std::vsnprintf(line, sizeof line, f, args);
    va_end(args);
    return line;
}

float inputAt(int64_t t) { return (float)(t % kInputPeriod + 1); }
bool sameBits(float a, float b) { return std::memcmp(&a, &b, sizeof a) == 0; }

enum class Act : uint8_t { Arm, Finish, ReleaseFinish, Erase, ReleaseErase, Play, Volume, Bias, Sidechain, AdoptVarispeed };

struct Event {
    int block;
    int looper;
    Act act;
    float value;
};

using Script = std::vector<Event>;

void addTake(Script& s, int looper, int armBlock, int target) {
    s.push_back({ armBlock, looper, Act::Arm, (float)target });
    const int finishBlock = armBlock + target / kBlock - 4;
    s.push_back({ finishBlock, looper, Act::Finish, 0.0f });
    s.push_back({ finishBlock + 1, looper, Act::ReleaseFinish, 0.0f });
}

void addErase(Script& s, int looper, int block) {
    s.push_back({ block, looper, Act::Erase, 0.0f });
    s.push_back({ block + 4, looper, Act::ReleaseErase, 0.0f });
}

Script mainScript() {
    Script s;
    addTake(s, 0, 4, 24000);
    addTake(s, 1, 210, 48000);
    s.push_back({ 600, 1, Act::Bias, 37.0f });
    addTake(s, 2, 600, 12000);
    s.push_back({ 600, 2, Act::Volume, 0.5f });
    s.push_back({ 600, 2, Act::Sidechain, 1.0f });
    s.push_back({ 720, kVarispeedLooper, Act::AdoptVarispeed, 0.0f });
    s.push_back({ 720, kVarispeedLooper, Act::Volume, 0.9f });
    for (int k = 0, base = 760; base + 150 < kScriptBlocks; k++, base += 150) {
        addTake(s, 4, base, 6000 + 512 * (k % 5));
        addErase(s, 4, base + 100);
        addTake(s, 5, base + 96, 3000 + 256 * (k % 7));
        addErase(s, 5, base + 140);
    }
    s.push_back({ 1300, 2, Act::Volume, 0.8f });
    s.push_back({ 1500, 0, Act::Play, 0.0f });
    s.push_back({ 1700, 0, Act::Play, 1.0f });
    std::stable_sort(s.begin(), s.end(), [](const Event& a, const Event& b) { return a.block < b.block; });
    return s;
}

Script chainScript(int startBlock) {
    Script s;
    addTake(s, 6, startBlock + 40, 9000);
    addErase(s, 0, startBlock + 200);
    addTake(s, 7, startBlock + 250, 15000);
    addErase(s, 2, startBlock + 420);
    std::stable_sort(s.begin(), s.end(), [](const Event& a, const Event& b) { return a.block < b.block; });
    return s;
}

int64_t boundaryAfter(const Script& s, int looper, int64_t from) {
    int64_t best = kNoBoundary;
    for (const Event& e : s)
        if (e.looper == looper && (int64_t)e.block * kBlock >= from) best = std::min(best, (int64_t)e.block * kBlock);
    return best;
}

struct ZoneUI {
    std::map<std::string, float*> zones;
    std::vector<std::string> path;
    void openVerticalBox(const char* l) { path.push_back(l); }
    void closeBox() { path.pop_back(); }
    void put(const char* l, float* z) { zones[path.back() + "/" + l] = z; }
    void addButton(const char* l, float* z) { put(l, z); }
    void addCheckButton(const char* l, float* z) { put(l, z); }
    void addHorizontalSlider(const char* l, float* z, float, float, float, float) { put(l, z); }
    void addHorizontalBargraph(const char* l, float* z, float, float) { put(l, z); }
};

struct Rig {
    SamplePool* pool;
    std::unique_ptr<LoopEngine> engine;
    ZoneUI ui;
    std::vector<float> in = std::vector<float>(kBlock);
    std::vector<float> sum = std::vector<float>(kBlock);
    std::vector<double> phase = std::vector<double>(kBlock);
    std::vector<float> soloBuffer[LoopEngine::kLoopers];
    float* solos[LoopEngine::kLoopers];
    double ph = 0.0;
    bool inputSilent = false;
    int64_t t = 0;
    size_t nextEvent = 0;

    explicit Rig(SamplePool* p) : pool(p), engine(std::make_unique<LoopEngine>(p)) {
        engine->buildUserInterface(&ui);
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            soloBuffer[lp].assign(kBlock, 0.0f);
            solos[lp] = soloBuffer[lp].data();
        }
    }

    float& zone(int looper, const char* field) {
        char key[40];
        std::snprintf(key, sizeof key, "looper%2d/%s", looper, field);
        return *ui.zones.at(key);
    }

    void adoptVarispeed(int looper) {
        LoopEngine::StoredTake take;
        take.track.reserve(pool, LoopEngine::kMaxLen);
        const int tail = kVarispeedLength + LoopEngine::kSeam + 3;
        for (int i = 0; i <= tail; i++) take.track.write(i, inputAt(kVarispeedSource + i));
        take.tailEnd = tail;
        take.wlen = kVarispeedLength;
        take.rsm = 0.0;
        take.coff = 0.0;
        take.rposAtTop = 1234.5;
        take.s = 1.0;
        take.v = 0.5;
        engine->adoptTake(looper, take);
        zone(looper, "play") = 1.0f;
    }

    void apply(const Event& e) {
        switch (e.act) {
        case Act::Arm:
            zone(e.looper, "rec") = 1.0f;
            zone(e.looper, "finishtarget") = e.value;
            zone(e.looper, "play") = 1.0f;
            break;
        case Act::Finish:
            zone(e.looper, "rec") = 0.0f;
            zone(e.looper, "finishreq") = 1.0f;
            break;
        case Act::ReleaseFinish: zone(e.looper, "finishreq") = 0.0f; break;
        case Act::Erase: zone(e.looper, "erase") = 1.0f; break;
        case Act::ReleaseErase: zone(e.looper, "erase") = 0.0f; break;
        case Act::Play: zone(e.looper, "play") = e.value; break;
        case Act::Volume: zone(e.looper, "vol") = e.value; break;
        case Act::Bias: zone(e.looper, "latencybias") = e.value; break;
        case Act::Sidechain: zone(e.looper, "sidechainsrc") = e.value; break;
        case Act::AdoptVarispeed: adoptVarispeed(e.looper); break;
        }
    }

    void applyEvents(const Script& s, int block) {
        while (nextEvent < s.size() && s[nextEvent].block < block) nextEvent++;
        while (nextEvent < s.size() && s[nextEvent].block == block) apply(s[nextEvent++]);
    }

    void render() {
        for (int i = 0; i < kBlock; i++) {
            in[(size_t)i] = inputSilent ? 0.0f : inputAt(t + i);
            phase[(size_t)i] = ph;
            ph += 1.0;
            if (ph >= kMasterLen) ph -= kMasterLen;
        }
        const LoopEngine::Inputs li{ in.data(), phase.data(), 0.0f, 1.0f, 1.0f, (float)kMasterLen, 0.0f, 4.0f, 0.0f };
        engine->compute(kBlock, li, sum.data(), solos);
        t += kBlock;
    }

    LoopJournal::Master master() const {
        LoopJournal::Master m;
        m.phase = phase[kBlock - 1];
        m.phaseSlope = 1.0;
        m.audioSampleCount = t;
        m.heardMicros = (double)t * 1e6 / kRate;
        m.masterLen = (float)kMasterLen;
        m.recordedBeats = 4.0f;
        m.recordedBpm = 120.0f;
        m.effSpeed = 1.0f;
        m.manualSpeed = 1.0f;
        m.masterLooper = 0;
        return m;
    }

    uint32_t settledMask() const {
        uint32_t mask = 0;
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++)
            if (engine->takeState(lp) == LoopEngine::TakeState::Settled) mask |= 1u << lp;
        return mask;
    }

    void setControls(const LoopJournal::Controls& c) {
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            const uint32_t bit = 1u << lp;
            zone(lp, "vol") = c.volume[lp];
            zone(lp, "play") = c.playing & bit ? 1.0f : 0.0f;
            zone(lp, "sidechainsrc") = c.sidechain & bit ? 1.0f : 0.0f;
            zone(lp, "latencybias") = c.latencyBias[lp];
        }
    }
};

struct Reference {
    std::vector<float> solo[kWatched];
    std::vector<float> mix;
    std::vector<double> phase;
    std::vector<uint32_t> settled;
    std::vector<std::array<LoopEngine::LooperControls, kWatched>> controls;
    uint32_t finalFreeChunks = 0;
    double seconds = 0.0;
};

double now() {
    timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

void keepBlock(Reference& r, const Rig& rig) {
    for (int lp = 0; lp < kWatched; lp++) r.solo[lp].insert(r.solo[lp].end(), rig.solos[lp], rig.solos[lp] + kBlock);
    r.mix.insert(r.mix.end(), rig.sum.begin(), rig.sum.end());
    r.phase.insert(r.phase.end(), rig.phase.begin(), rig.phase.end());
    r.settled.push_back(rig.settledMask());
    std::array<LoopEngine::LooperControls, kWatched> c;
    for (int lp = 0; lp < kWatched; lp++) c[(size_t)lp] = rig.engine->controlsOf(lp);
    r.controls.push_back(c);
}

Reference renderReference(const Script& script) {
    unsetenv(SamplePool::kSharedPathVariable);
    Reference r;
    SamplePool pool;
    pool.init(kPoolBytes);
    Rig rig(&pool);
    const double began = now();
    for (int b = 0; b < kReferenceBlocks; b++) {
        rig.applyEvents(script, b);
        rig.render();
        keepBlock(r, rig);
    }
    r.seconds = now() - began;
    r.finalFreeChunks = pool.freeChunks();
    return r;
}

struct TrialShared {
    std::atomic<int64_t> lastBlock{-1};
    std::atomic<uint64_t> published{0};
    std::atomic<int> publishCalls{0};
    std::atomic<int> recovery{0};
    std::atomic<uint64_t> recoveredSequence{0};
    std::atomic<int64_t> moment{-1};
    std::atomic<uint32_t> restoredMask{0};
    std::atomic<int64_t> compared{0};
    std::atomic<int64_t> differing{0};
    std::atomic<int64_t> takeSamplesChecked{0};
    std::atomic<int64_t> takeSamplesWrong{0};
    std::atomic<int64_t> chainBase{0};
    std::atomic<int64_t> chainRendered{0};
    std::atomic<uint64_t> chainRecoveredSequence{0};
    uint32_t chainSettled[kChainBlocks];
    float chainSolo[kWatched][(size_t)kChainBlocks * kBlock];

    void reset() {
        lastBlock = -1;
        published = 0;
        publishCalls = 0;
        recovery = 0;
        recoveredSequence = 0;
        moment = -1;
        restoredMask = 0;
        compared = 0;
        differing = 0;
        takeSamplesChecked = 0;
        takeSamplesWrong = 0;
    }
};

TrialShared* g_shared = nullptr;

void killSelf(int) { kill(getpid(), SIGKILL); }

class CuttingJournal : public LoopJournal {
public:
    CuttingJournal(SamplePool& pool, int cutAt) : LoopJournal(pool, kRate), m_cutAt(cutAt) {}

protected:
    bool publishPayload(const void* payload, size_t bytes) override {
        const int call = ++m_calls;
        g_shared->publishCalls.store(call);
        if (call != m_cutAt) return LoopJournal::publishPayload(payload, bytes);
        cutInside(payload, bytes);
        return false;
    }

private:
    void cutInside(const void* payload, size_t bytes) {
        const size_t page = (size_t)sysconf(_SC_PAGESIZE);
        const size_t half = bytes / 2;
        const size_t lead = (half + page - 1) / page * page;
        const size_t rest = (bytes - half + page - 1) / page * page;
        uint8_t* area = static_cast<uint8_t*>(mmap(nullptr, lead + rest, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        if (area == MAP_FAILED) kill(getpid(), SIGKILL);
        uint8_t* start = area + lead - half;
        std::memcpy(start, payload, bytes);
        mprotect(area + lead, rest, PROT_NONE);
        struct sigaction sa;
        std::memset(&sa, 0, sizeof sa);
        sa.sa_handler = killSelf;
        sigaction(SIGSEGV, &sa, nullptr);
        sigaction(SIGBUS, &sa, nullptr);
        LoopJournal::publishPayload(start, bytes);
        kill(getpid(), SIGKILL);
    }

    int m_cutAt;
    int m_calls = 0;
};

template <class Body>
int inChild(Body body) {
    std::fflush(stdout);
    std::fflush(stderr);
    const pid_t pid = fork();
    if (pid == 0) {
        failures = 0;
        const int f = body();
        std::fflush(stdout);
        std::fflush(stderr);
        _exit(f > 100 ? 100 : f);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

int taskCount() {
    DIR* d = opendir("/proc/self/task");
    if (!d) return -1;
    int n = 0;
    while (dirent* e = readdir(d)) if (e->d_name[0] != '.') n++;
    closedir(d);
    return n;
}

struct ChunkOwners {
    std::vector<int> looper;
    std::vector<uint32_t> serial;
    LoopEngine::StoredTake probe;
    std::vector<uint32_t> map = std::vector<uint32_t>((size_t)LoopJournal::kSlotsPerTake);
    std::vector<uint32_t> payload = std::vector<uint32_t>(SamplePool::kJournalSlotBytes / sizeof(uint32_t));
    int64_t checkedChunks = 0;
    int64_t violations = 0;
    int64_t journalsRead = 0;
    int64_t undecodable = 0;

    explicit ChunkOwners(SamplePool& pool) : looper(pool.totalChunks(), -1), serial(pool.totalChunks(), 0u) {
        probe.track.reserve(&pool, LoopEngine::kMaxLen);
    }

    void check(const LoopEngine& engine, SamplePool& pool) {
        const SamplePool::JournalRecovery found = pool.recoverJournal(payload.data(), payload.size() * sizeof(uint32_t));
        if (!found.found) return;
        LoopJournal::Decoded d;
        if (LoopJournal::decode(payload.data(), found.bytes, pool.totalChunks(), kRate, d)) { undecodable++; return; }
        journalsRead++;
        std::vector<uint32_t> touched;
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            if (engine.chunksHeld(lp) == 0) continue;
            probe.serial = engine.takeSerial(lp);
            if (!engine.shareTake(lp, probe)) continue;
            const int n = probe.track.copyChunkMap(map.data(), (int)map.size());
            for (int k = 0; k < n; k++) {
                const uint32_t c = map[(size_t)k];
                if (c == SamplePool::kNone) continue;
                looper[c] = lp;
                serial[c] = probe.serial;
                touched.push_back(c);
            }
            probe.track.clear();
        }
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
            const LoopJournal::PayloadLooper& L = d.looper[lp];
            if (!L.settled) continue;
            for (uint32_t k = 0; k < L.chunkCount; k++) {
                const uint32_t c = d.chunks[(size_t)L.firstChunk + k];
                if (c == SamplePool::kNone) continue;
                checkedChunks++;
                if (looper[c] >= 0 && (looper[c] != lp || serial[c] != L.serial)) violations++;
            }
        }
        for (uint32_t c : touched) looper[c] = -1;
    }
};

void naivePublish(const LoopEngine& engine, SamplePool& pool, LoopEngine::StoredTake& probe, std::vector<uint32_t>& out, double phase, int64_t count) {
    uint8_t* bytes = reinterpret_cast<uint8_t*>(out.data());
    uint32_t* words = out.data() + LoopJournal::kChunksOffset / sizeof(uint32_t);
    uint32_t entries = 0;
    uint32_t mask = 0;
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
        LoopJournal::PayloadLooper L;
        std::memset(&L, 0, sizeof L);
        L.volume = 1.0f;
        if (engine.takeState(lp) == LoopEngine::TakeState::Settled) {
            probe.serial = engine.takeSerial(lp);
            engine.describeTake(lp, phase, probe);
            if (engine.shareTake(lp, probe)) {
                const int n = probe.track.copyChunkMap(words + entries, (int)(LoopJournal::kLargestChunkEntries - entries));
                L.settled = 1;
                L.serial = probe.serial;
                L.tailEnd = probe.tailEnd;
                L.firstChunk = entries;
                L.chunkCount = (uint32_t)n;
                L.chunksHeld = (uint32_t)probe.track.chunksHeld();
                L.wlen = probe.wlen;
                L.rsm = probe.rsm;
                L.coff = probe.coff;
                L.rposAtTop = probe.rposAtTop;
                L.s = probe.s;
                L.v = probe.v;
                entries += (uint32_t)n;
                mask |= 1u << lp;
                probe.track.clear();
            }
        }
        std::memcpy(bytes + LoopJournal::kLoopersOffset + (size_t)lp * sizeof L, &L, sizeof L);
    }
    LoopJournal::PayloadHead h;
    std::memset(&h, 0, sizeof h);
    h.magic = LoopJournal::kMagic;
    h.format = LoopJournal::kFormat;
    h.loopers = LoopEngine::kLoopers;
    h.chunkSamples = SamplePool::kChunkSamples;
    h.poolChunks = pool.totalChunks();
    h.sampleRate = kRate;
    h.chunkEntries = entries;
    h.audioSampleCount = count;
    h.masterPhase = phase;
    h.phaseSlope = 1.0;
    h.masterLen = (float)kMasterLen;
    h.effSpeed = 1.0f;
    h.manualSpeed = 1.0f;
    h.settledLoopers = mask;
    std::memcpy(bytes, &h, sizeof h);
    pool.publishJournal(out.data(), LoopJournal::kChunksOffset + (size_t)entries * sizeof(uint32_t));
}

bool sameOutput(const Reference& ref, const Rig& rig, int block) {
    const size_t at = (size_t)block * kBlock;
    for (int i = 0; i < kBlock; i++)
        if (!sameBits(ref.mix[at + (size_t)i], rig.sum[(size_t)i])) return false;
    for (int lp = 0; lp < kWatched; lp++)
        for (int i = 0; i < kBlock; i++)
            if (!sameBits(ref.solo[lp][at + (size_t)i], rig.solos[lp][i])) return false;
    return true;
}

void unsetKeepsToday(const Script& script, const Reference& ref) {
    const int result = inChild([&] {
        unsetenv(SamplePool::kSharedPathVariable);
        SamplePool pool;
        pool.init(kPoolBytes);
        LoopJournal journal(pool, kRate);
        const int tasksBefore = taskCount();
        const bool started = journal.start();
        const int tasksAfter = taskCount();
        expect(!pool.shared() && !journal.enabled() && journal.recover() == LoopJournal::Recovery::PrivatePool,
               "unset ALOOP_SHARED_POOL: the pool is private and the journal is off, nothing to recover");
        expect(!started && tasksBefore == tasksAfter, format("unset: no publisher thread starts (%d threads before, %d after)", tasksBefore, tasksAfter));
        Rig rig(&pool);
        int differingBlocks = 0;
        for (int b = 0; b < kReferenceBlocks; b++) {
            rig.applyEvents(script, b);
            rig.render();
            journal.afterBlock(*rig.engine, rig.master(), kBlock);
            if (!sameOutput(ref, rig, b)) differingBlocks++;
        }
        const LoopJournal::Stats st = journal.stats();
        expect(differingBlocks == 0, format("unset: every mix and looper sample of %d blocks equals the engine without a journal (%d blocks differ)", kReferenceBlocks, differingBlocks));
        expect(st.snapshots == 0 && st.published == 0 && st.sharesTaken == 0, "unset: no snapshot, publish or share happened");
        expect(pool.freeChunks() == ref.finalFreeChunks, format("unset: %u free chunks at the end, as without a journal (%u)", pool.freeChunks(), ref.finalFreeChunks));
        return failures;
    });
    expect(result == 0, "an unset ALOOP_SHARED_POOL leaves today's behaviour");
}

uint64_t freshFileChangesNothing(const Script& script, const Reference& ref) {
    const std::string path = g_dir + "/fresh.pool";
    unlink(path.c_str());
    g_shared->reset();
    const int result = inChild([&] {
        setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
        SamplePool pool;
        pool.init(kPoolBytes);
        LoopJournal journal(pool, kRate);
        expect(pool.shared() && !pool.resumed() && journal.enabled(), "fresh file: the pool is shared and new, the journal is on");
        expect(journal.recover() == LoopJournal::Recovery::NoJournal && pool.freeChunks() == pool.totalChunks(),
               "fresh file: no journal to recover, nothing adopted");
        expect(journal.start(), "fresh file: the publisher thread starts");
        Rig rig(&pool);
        ChunkOwners owners(pool);
        int differingBlocks = 0;
        timespec next;
        clock_gettime(CLOCK_MONOTONIC, &next);
        for (int b = 0; b < kReferenceBlocks; b++) {
            rig.applyEvents(script, b);
            rig.render();
            journal.afterBlock(*rig.engine, rig.master(), kBlock);
            if (!sameOutput(ref, rig, b)) differingBlocks++;
            if (g_liveJournalReads) owners.check(*rig.engine, pool);
            if (b == kScriptBlocks / 2) {
                journal.stop();
                journal.start();
            }
            next.tv_nsec += kPacedNanosPerBlock;
            while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; next.tv_sec++; }
            clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
        }
        journal.stop();
        const LoopJournal::Stats st = journal.stats();
        expect(differingBlocks == 0, format("fresh file: every mix and looper sample of %d blocks equals the engine without a journal (%d blocks differ)", kReferenceBlocks, differingBlocks));
        expect(st.published == st.snapshots && st.publishFailures == 0 && st.published > 10,
               format("fresh file: %llu snapshots, %llu published, %llu failed, %llu blocks found the outbox busy, %llu chunk shares taken, publisher stopped and restarted once",
                      (unsigned long long)st.snapshots, (unsigned long long)st.published, (unsigned long long)st.publishFailures,
                      (unsigned long long)st.outboxBusy, (unsigned long long)st.sharesTaken));
        if (g_liveJournalReads)
            expect(owners.violations == 0 && owners.journalsRead > 1000 && owners.undecodable == 0,
                   format("invariant: after each of %d blocks the newest recoverable journal (%lld read) names %lld chunks in all, none held by any other take (%lld violations)",
                          kReferenceBlocks, (long long)owners.journalsRead, (long long)owners.checkedChunks, (long long)owners.violations));
        std::vector<uint32_t> payload(SamplePool::kJournalSlotBytes / sizeof(uint32_t));
        const SamplePool::JournalRecovery found = pool.recoverJournal(payload.data(), payload.size() * sizeof(uint32_t));
        LoopJournal::Decoded d;
        const char* why = found.found ? LoopJournal::decode(payload.data(), found.bytes, pool.totalChunks(), kRate, d) : "none";
        expect(!why && d.head.settledLoopers == rig.settledMask() && d.head.audioSampleCount > 0,
               format("fresh file: the last journal (sequence %llu) names the loopers settled at the end (mask %x, engine %x)",
                      (unsigned long long)found.sequence, d.head.settledLoopers, rig.settledMask()));
        g_shared->published = st.published;
        return failures;
    });
    unlink(path.c_str());
    expect(result == 0, "a fresh shared file with no journal leaves today's output and publishes journals");
    return g_shared->published.load();
}

void naiveJournalIsCaught(const Script& script) {
    const std::string path = g_dir + "/naive.pool";
    unlink(path.c_str());
    const int result = inChild([&] {
        setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
        SamplePool pool;
        pool.init(kPoolBytes);
        Rig rig(&pool);
        ChunkOwners owners(pool);
        LoopEngine::StoredTake probe;
        probe.track.reserve(&pool, LoopEngine::kMaxLen);
        std::vector<uint32_t> out(LoopJournal::kLargestPayload / sizeof(uint32_t));
        for (int b = 0; b < kScriptBlocks; b++) {
            rig.applyEvents(script, b);
            rig.render();
            if (b % kNaivePublishBlocks == 0) naivePublish(*rig.engine, pool, probe, out, rig.phase[kBlock - 1], rig.t);
            owners.check(*rig.engine, pool);
        }
        expect(owners.violations > 0,
               format("control: a journal that copies chunk maps without holding them names chunks a newer take reuses (%lld violations in %lld journal reads)",
                      (long long)owners.violations, (long long)owners.journalsRead));
        return failures;
    });
    unlink(path.c_str());
    expect(result == 0, "the invariant check catches a journal that does not hold its chunks");
}

LoopBalance fadedOut() {
    LoopBalance b;
    b.allLoops = 0.0f;
    for (int lp = 0; lp < LoopBalance::kLoops; lp++) b.ride[(size_t)lp] = lp % 3 == 2 ? LoopRide::louderThanTheRest(0.7f, 0.1f) : LoopRide::inBalance(1.0f / (float)(lp + 1));
    return b;
}

bool sameBalance(const LoopBalance& a, const LoopBalance& b) {
    bool same = a.allLoops == b.allLoops;
    for (size_t lp = 0; lp < a.ride.size(); lp++)
        same = same && a.ride[lp].at == b.ride[lp].at && a.ride[lp].volume == b.ride[lp].volume && a.ride[lp].top == b.ride[lp].top && a.ride[lp].joined == b.ride[lp].joined;
    return same;
}

int runScript(const Script& script, const std::string& path, int cutAt, int64_t killAfterNanos) {
    setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
    SamplePool pool;
    pool.init(kPoolBytes);
    CuttingJournal journal(pool, cutAt);
    expect(pool.shared() && journal.recover() == LoopJournal::Recovery::NoJournal, "killed run: a fresh shared pool with no journal");
    liveLoopBalance().write(fadedOut());
    journal.start();
    Rig rig(&pool);
    if (killAfterNanos > 0)
        std::thread([killAfterNanos] {
            timespec ts{ (time_t)(killAfterNanos / 1000000000LL), (long)(killAfterNanos % 1000000000LL) };
            while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {}
            kill(getpid(), SIGKILL);
        }).detach();
    timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (int b = 0; b < kReferenceBlocks; b++) {
        rig.applyEvents(script, b);
        rig.render();
        journal.afterBlock(*rig.engine, rig.master(), kBlock);
        g_shared->lastBlock.store(b);
        g_shared->published.store(journal.stats().published);
        next.tv_nsec += kPacedNanosPerBlock;
        while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; next.tv_sec++; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
    }
    journal.stop();
    return failures;
}

void checkTakes(const LoopJournal& journal, int64_t& checked, int64_t& wrong) {
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) {
        if (!journal.restoredSettled(lp)) continue;
        const LoopEngine::StoredTake& take = journal.restoredTake(lp);
        const int last = take.tailEnd >= 0 ? take.tailEnd : (int)take.wlen - 1;
        const int64_t first = (int64_t)take.track.read(0) - 1;
        for (int i = 0; i <= last; i++) {
            checked++;
            if (!sameBits(take.track.read(i), inputAt(first + i))) wrong++;
        }
    }
}

struct Expected {
    const float* solo[kWatched];
    int64_t base;
    int64_t end;
    const Script* events;
    const uint32_t* settled;
    const Reference* ref;
};

Expected fromReference(const Reference& ref, const Script& script) {
    Expected x;
    for (int lp = 0; lp < kWatched; lp++) x.solo[lp] = ref.solo[lp].data();
    x.base = 0;
    x.end = kReferenceSamples;
    x.events = &script;
    x.settled = ref.settled.data();
    x.ref = &ref;
    return x;
}

int restoreAndCompare(const Expected& x, const std::string& path, int64_t gap, bool publishAfter) {
    setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
    SamplePool pool;
    pool.init(kPoolBytes);
    expect(pool.shared() && pool.resumed(), "restart: the pool file is resumed");
    LoopJournal journal(pool, kRate);
    const LoopJournal::Recovery recovery = journal.recover();
    g_shared->recovery.store((int)recovery);
    g_shared->recoveredSequence.store(journal.recoveredSequence());
    if (recovery == LoopJournal::Recovery::NoJournal) return failures;
    const LoopJournal::PayloadHead& h = journal.restoredHead();
    const int64_t c = h.audioSampleCount;
    g_shared->moment.store(c);
    const int64_t momentBlock = (c - x.base) / kBlock - 1;
    if (recovery == LoopJournal::Recovery::NoTakes) {
        if (momentBlock >= 0) expect(x.settled[momentBlock] == 0, "restart: a journal without takes was published when no looper was settled");
        return failures;
    }
    expect(recovery == LoopJournal::Recovery::Restored,
           format("restart: the journal is restored (recovery %d, %s)", (int)recovery, journal.rejection() ? journal.rejection() : "accepted"));
    if (recovery != LoopJournal::Recovery::Restored) return failures;
    g_shared->restoredMask.store(h.settledLoopers);
    expect(sameBalance(journal.restoredControls().balance, fadedOut()), "restart: the balance of loops faded to silence comes back, through a second restart too");
    expect(c >= x.base && (c - x.base) % kBlock == 0, "restart: the journal's moment is a block end");
    if (momentBlock >= 0)
        expect(h.settledLoopers == x.settled[momentBlock],
               format("restart: the journal holds exactly the loopers settled at its moment (%x, uninterrupted run %x)", h.settledLoopers, x.settled[momentBlock]));
    if (x.ref) {
        const Reference& ref = *x.ref;
        expect(h.masterPhase == ref.phase[(size_t)c - 1], "restart: the journal's master phase is the uninterrupted run's at its moment");
        const LoopJournal::Controls& rc = journal.restoredControls();
        bool controlsSame = true;
        for (int lp = 0; lp < kWatched; lp++) {
            const LoopEngine::LooperControls& w = ref.controls[(size_t)momentBlock][(size_t)lp];
            const uint32_t bit = 1u << lp;
            controlsSame = controlsSame && rc.volume[lp] == w.vol && ((rc.playing & bit) != 0) == (w.play >= 0.5f) &&
                           ((rc.sidechain & bit) != 0) == (w.sidechainSrc >= 0.5f) && rc.latencyBias[lp] == w.latencyBias;
        }
        expect(controlsSame && rc.masterLen == (long)kMasterLen && rc.beats == 4.0 && rc.bpm == 120.0 && rc.masterLooper == 0,
               "restart: play, volume, sidechain and latency bias of every looper and the master controls are those at the moment");
    }
    int64_t takeChecked = 0, takeWrong = 0;
    checkTakes(journal, takeChecked, takeWrong);
    g_shared->takeSamplesChecked.store(takeChecked);
    g_shared->takeSamplesWrong.store(takeWrong);
    expect(takeWrong == 0 && takeChecked > 0,
           format("restart: every restored take is one unbroken run of its input (%lld samples, %lld wrong), so no chunk it names was reused", (long long)takeChecked, (long long)takeWrong));

    Rig rig(&pool);
    rig.setControls(journal.restoredControls());
    if (gap > 0) {
        const int64_t skipped = journal.framesSkippedUntil(h.heardMicros + (double)(gap + 1) * 1e6 / kRate);
        expect(skipped == gap, format("restart: %lld frames skipped from the clock, %lld expected", (long long)skipped, (long long)gap));
    }
    const uint32_t generationBefore = restoredLoops().generation.load();
    const bool appliedOnce = journal.applyRestore(*rig.engine, gap);
    expect(appliedOnce && !journal.applyRestore(*rig.engine, gap), "restart: the restore applies once, on the first block");
    expect(restoredLoops().generation.load() == generationBefore + 1 && restoredLoops().loops.load() == h.settledLoopers &&
           restoredLoops().masterLen.load() == (long)kMasterLen,
           "restart: the grid is told which loops came back");
    LoopBalance told;
    uint32_t version = 0;
    expect(restoredLoops().balance.read(told, version) && sameBalance(told, fadedOut()), "restart: and in which balance");
    rig.t = c + gap;
    rig.ph = journal.firstBlockMasterPhase(gap);
    if (x.ref) expect(rig.ph == x.ref->phase[(size_t)(c + gap)], "restart: the first block's master phase is the uninterrupted run's at that sample");
    if (publishAfter) journal.start();
    const int64_t from = c + gap + LoopEngine::kSeam;
    int64_t until[kWatched] = {};
    for (int lp = 0; lp < kWatched; lp++)
        if (h.settledLoopers >> lp & 1u)
            until[lp] = std::min({ c + gap + (int64_t)kRestoreBlocks * kBlock, x.end, boundaryAfter(*x.events, lp, c) });
    int64_t compared = 0, differing = 0;
    for (int b = 0; b < kRestoreBlocks; b++) {
        const int64_t blockStart = rig.t;
        rig.render();
        if (publishAfter) journal.afterBlock(*rig.engine, rig.master(), kBlock);
        for (int lp = 0; lp < kWatched; lp++) {
            for (int i = 0; i < kBlock; i++) {
                const int64_t s = blockStart + i;
                if (s < from || s >= until[lp]) continue;
                compared++;
                if (!sameBits(x.solo[lp][s - x.base], rig.solos[lp][i])) differing++;
            }
        }
    }
    g_shared->compared.store(compared);
    g_shared->differing.store(differing);
    expect(differing == 0, format("restart: %lld restored looper samples from the journal's master phase%s equal the uninterrupted render bit for bit (%lld differ)",
                                  (long long)compared, gap ? " after a skipped gap" : "", (long long)differing));
    if (publishAfter) {
        journal.stop();
        std::vector<uint32_t> payload(SamplePool::kJournalSlotBytes / sizeof(uint32_t));
        const SamplePool::JournalRecovery found = pool.recoverJournal(payload.data(), payload.size() * sizeof(uint32_t));
        LoopJournal::Decoded d;
        const char* why = found.found ? LoopJournal::decode(payload.data(), found.bytes, pool.totalChunks(), kRate, d) : "none";
        expect(!why && found.sequence > journal.recoveredSequence(), "restart: the restarted process publishes journals of its own");
        if (!why) {
            bool serialsFollow = true;
            for (int lp = 0; lp < LoopEngine::kLoopers; lp++)
                if (d.looper[lp].settled && d.looper[lp].serial != rig.engine->takeSerial(lp)) serialsFollow = false;
            expect(serialsFollow, "restart: its journal names each restored take by the serial the engine gave it");
        }
    }
    return failures;
}

uint64_t nextRandom(uint64_t& state) {
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

void killTrials(const Script& script, const Reference& ref, uint64_t publishedWhole, int randomTrials, int cutTrials) {
    const Expected x = fromReference(ref, script);
    uint64_t rng = 0x9E3779B97F4A7C15ull;
    const int64_t pacedScriptNanos = (int64_t)kScriptBlocks * kPacedNanosPerBlock;
    int killed = 0, restored = 0, empty = 0, cutsRecoveredPrevious = 0;
    int64_t compared = 0, differing = 0, takeSamples = 0, takeWrong = 0;
    const int cutCeiling = (int)std::max<uint64_t>(3, publishedWhole * 3 / 4);
    for (int trial = 0; trial < randomTrials + cutTrials; trial++) {
        const bool cut = trial >= randomTrials;
        const int cutAt = cut ? 2 + (int)(nextRandom(rng) % (uint64_t)(cutCeiling - 1)) : 0;
        const int64_t killAfter = cut ? 0 : 1 + (int64_t)(nextRandom(rng) % (uint64_t)pacedScriptNanos);
        const int64_t gap = trial % 2 ? kGapFrames : 0;
        const std::string path = g_dir + format("/trial-%d.pool", trial);
        unlink(path.c_str());
        g_shared->reset();
        const int died = inChild([&] { return runScript(script, path, cutAt, killAfter); });
        const int64_t lastBlock = g_shared->lastBlock.load();
        const uint64_t seen = g_shared->published.load();
        const int calls = g_shared->publishCalls.load();
        const int after = inChild([&] { return restoreAndCompare(x, path, gap, true); });
        const LoopJournal::Recovery rec = (LoopJournal::Recovery)g_shared->recovery.load();
        const uint64_t seq = g_shared->recoveredSequence.load();
        const int64_t moment = g_shared->moment.load();
        if (died == 128 + SIGKILL) killed++;
        if (rec == LoopJournal::Recovery::Restored) restored++;
        if (rec == LoopJournal::Recovery::NoJournal || rec == LoopJournal::Recovery::NoTakes) empty++;
        compared += g_shared->compared.load();
        differing += g_shared->differing.load();
        takeSamples += g_shared->takeSamplesChecked.load();
        takeWrong += g_shared->takeSamplesWrong.load();
        const std::string how = cut ? format("cut inside publish %d", cutAt) : format("SIGKILL after %.1f ms", (double)killAfter * 1e-6);
        std::printf("trial %2d: %s; died at block %lld (exit %d) with %d publishes begun, %llu seen whole; restart recovered %s journal %llu at block %lld, loopers %x, gap %lld; %lld samples compared, %lld differ; take samples %lld, %lld wrong\n",
                    trial, how.c_str(), (long long)lastBlock, died, calls, (unsigned long long)seen,
                    rec == LoopJournal::Recovery::Restored ? "and restored" : rec == LoopJournal::Recovery::NoJournal ? "no" : "an empty",
                    (unsigned long long)seq, (long long)(moment >= 0 ? moment / kBlock - 1 : -1), g_shared->restoredMask.load(), (long long)gap,
                    (long long)g_shared->compared.load(), (long long)g_shared->differing.load(),
                    (long long)g_shared->takeSamplesChecked.load(), (long long)g_shared->takeSamplesWrong.load());
        expect(died == 128 + SIGKILL, format("trial %d: the writer died by SIGKILL (exit %d)", trial, died));
        expect(after == 0, format("trial %d: the restarted process passes every check", trial));
        if (rec == LoopJournal::Recovery::NoJournal) expect(seen == 0, format("trial %d: no journal survives only when none had been published (%llu seen)", trial, (unsigned long long)seen));
        else expect(seq >= seen && (calls == 0 || seq <= (uint64_t)calls), format("trial %d: the recovered journal %llu is the newest whole one (%llu seen, %d begun)", trial, (unsigned long long)seq, (unsigned long long)seen, calls));
        if (cut) {
            const bool previous = seq == (uint64_t)(cutAt - 1) && calls == cutAt;
            if (previous) cutsRecoveredPrevious++;
            expect(previous, format("trial %d: a publish cut at %d leaves journal %d, the one before it (recovered %llu)", trial, cutAt, cutAt - 1, (unsigned long long)seq));
        }
        unlink(path.c_str());
    }
    expect(compared > 1000000 && differing == 0,
           format("kill trials: %d SIGKILLed (%d at random times, %d inside a publish), %d restored, %d with nothing to restore; %lld looper samples compared bit for bit, %lld differ; %lld take samples checked, %lld wrong; %d cut publishes fell back to the journal before them",
                  killed, randomTrials, cutTrials, restored, empty, (long long)compared, (long long)differing, (long long)takeSamples, (long long)takeWrong, cutsRecoveredPrevious));
}

int runChainMiddle(const std::string& path, int cutAt) {
    setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
    SamplePool pool;
    pool.init(kPoolBytes);
    CuttingJournal journal(pool, cutAt);
    const LoopJournal::Recovery recovery = journal.recover();
    expect(recovery == LoopJournal::Recovery::Restored, "chain: the second process restores the first one's loops");
    if (recovery != LoopJournal::Recovery::Restored) return failures;
    Rig rig(&pool);
    rig.setControls(journal.restoredControls());
    journal.applyRestore(*rig.engine, 0);
    const int64_t base = journal.restoredHead().audioSampleCount;
    rig.t = base;
    rig.ph = journal.firstBlockMasterPhase(0);
    g_shared->chainBase.store(base);
    g_shared->chainRendered.store(0);
    g_shared->chainRecoveredSequence.store(journal.recoveredSequence());
    const int startBlock = (int)(base / kBlock);
    const Script events = chainScript(startBlock);
    journal.start();
    timespec next;
    clock_gettime(CLOCK_MONOTONIC, &next);
    for (int rel = 0; rel < kChainBlocks; rel++) {
        rig.applyEvents(events, startBlock + rel);
        rig.render();
        journal.afterBlock(*rig.engine, rig.master(), kBlock);
        for (int lp = 0; lp < kWatched; lp++)
            std::memcpy(&g_shared->chainSolo[lp][(size_t)rel * kBlock], rig.solos[lp], sizeof(float) * kBlock);
        g_shared->chainSettled[rel] = rig.settledMask();
        g_shared->chainRendered.store((int64_t)(rel + 1) * kBlock);
        next.tv_nsec += kPacedNanosPerBlock;
        while (next.tv_nsec >= 1000000000L) { next.tv_nsec -= 1000000000L; next.tv_sec++; }
        clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, nullptr);
    }
    journal.stop();
    return failures;
}

void chainTrials(const Script& script, uint64_t publishedWhole) {
    const int firstCuts[] = { (int)std::max<uint64_t>(3, publishedWhole * 2 / 5), (int)std::max<uint64_t>(4, publishedWhole * 3 / 5), 3 };
    const int secondCuts[] = { 3, 5, 1 };
    for (int k = 0; k < 3; k++) {
        const std::string path = g_dir + format("/chain-%d.pool", k);
        unlink(path.c_str());
        g_shared->reset();
        const int first = inChild([&] { return runScript(script, path, firstCuts[k], 0); });
        const uint64_t firstSequence = (uint64_t)firstCuts[k] - 1;
        const int middle = inChild([&] { return runChainMiddle(path, secondCuts[k]); });
        const uint64_t middleRecovered = g_shared->chainRecoveredSequence.load();
        const int middleCalls = g_shared->publishCalls.load();
        const int64_t base = g_shared->chainBase.load();
        const Script events = chainScript((int)(base / kBlock));
        Expected x;
        for (int lp = 0; lp < kWatched; lp++) x.solo[lp] = g_shared->chainSolo[lp];
        x.base = base;
        x.end = base + g_shared->chainRendered.load();
        x.events = &events;
        x.settled = g_shared->chainSettled;
        x.ref = nullptr;
        const int last = inChild([&] { return restoreAndCompare(x, path, 0, true); });
        const uint64_t lastRecovered = g_shared->recoveredSequence.load();
        const LoopJournal::Recovery rec = (LoopJournal::Recovery)g_shared->recovery.load();
        std::printf("chain %d: first process cut inside publish %d (exit %d); second restored journal %llu at block %lld, cut inside its publish %d after %lld blocks (exit %d); third recovered journal %llu (%s), loopers %x, %lld samples compared, %lld differ\n",
                    k, firstCuts[k], first, (unsigned long long)middleRecovered, (long long)(base / kBlock - 1), middleCalls,
                    (long long)(g_shared->chainRendered.load() / kBlock), middle, (unsigned long long)lastRecovered,
                    rec == LoopJournal::Recovery::Restored ? "restored" : "not restored", g_shared->restoredMask.load(),
                    (long long)g_shared->compared.load(), (long long)g_shared->differing.load());
        expect(first == 128 + SIGKILL && middleRecovered == firstSequence, format("chain %d: the first process died inside publish %d and the second recovered journal %llu", k, firstCuts[k], (unsigned long long)firstSequence));
        expect(middle == 128 + SIGKILL && middleCalls == secondCuts[k], format("chain %d: the second process died inside its own publish %d", k, secondCuts[k]));
        expect(last == 0 && rec == LoopJournal::Recovery::Restored && lastRecovered == middleRecovered + (uint64_t)secondCuts[k] - 1,
               format("chain %d: the third process restores the second one's last whole journal (%llu) and renders it bit for bit", k, (unsigned long long)(middleRecovered + secondCuts[k] - 1)));
        unlink(path.c_str());
    }
}

int recordThenDie(const std::string& path, int silentBlocks, int blocks, const Script& script) {
    setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
    SamplePool pool;
    pool.init(kPoolBytes);
    LoopJournal journal(pool, kRate);
    journal.recover();
    journal.start();
    Rig rig(&pool);
    for (int b = 0; b < blocks; b++) {
        rig.inputSilent = b < silentBlocks;
        rig.applyEvents(script, b);
        rig.render();
        journal.afterBlock(*rig.engine, rig.master(), kBlock);
        std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    kill(getpid(), SIGKILL);
    return 1;
}

int comeBackSilent(const std::string& path, uint32_t loops) {
    setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
    SamplePool pool;
    pool.init(kPoolBytes);
    LoopJournal journal(pool, kRate);
    const LoopJournal::Recovery recovery = journal.recover();
    expect(recovery == LoopJournal::Recovery::Restored && journal.restoredHead().settledLoopers == loops,
           format("silent loops: after kill -9 loops %x of %x come back (recovery %d)", journal.restoredHead().settledLoopers, loops, (int)recovery));
    if (recovery != LoopJournal::Recovery::Restored) return failures;
    expect(journal.restoredControls().masterLen == (long)kMasterLen && journal.restoredControls().bpm == 120.0 && journal.restoredTake(0).wlen == 24000.0,
           "silent loops: the first one brings its length and tempo back");
    Rig rig(&pool);
    rig.setControls(journal.restoredControls());
    journal.applyRestore(*rig.engine, 0);
    rig.ph = journal.firstBlockMasterPhase(0);
    journal.start();
    for (int b = 0; b < 20; b++) rig.render();
    expect(rig.settledMask() == loops, format("silent loops: they stay loops while they play (%x)", rig.settledMask()));
    rig.zone(0, "erase") = 1.0f;
    for (int b = 0; b < 20; b++) rig.render();
    rig.zone(0, "erase") = 0.0f;
    rig.render();
    expect(rig.settledMask() == (loops & ~1u), format("silent loops: an erase takes one away (%x)", rig.settledMask()));
    return failures;
}

void silentLoopsComeBack() {
    Script three;
    addTake(three, 0, 4, 24000);
    addTake(three, 1, 220, 12000);
    addTake(three, 2, 400, 12000);
    Script one;
    addTake(one, 0, 4, 24000);
    const std::string path = g_dir + "/silent.pool";
    for (const auto& [script, silentBlocks, blocks, loops] : { std::tuple<Script, int, int, uint32_t>{ three, 380, 560, 7u }, { one, 400, 400, 1u } }) {
        unlink(path.c_str());
        const int died = inChild([&, s = &script, q = silentBlocks, n = blocks] { return recordThenDie(path, q, n, *s); });
        const int after = inChild([&, l = loops] { return comeBackSilent(path, l); });
        expect(died == 128 + SIGKILL && after == 0, "silent loops: a loop without a sound in it survives a kill -9 like any other");
        unlink(path.c_str());
    }
}

}

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: %s <scratch directory> asan|tsan\n", argv[0]);
        return 2;
    }
    g_dir = argv[1];
    const bool tsan = std::strcmp(argv[2], "tsan") == 0;
    g_liveJournalReads = !tsan;
    g_cutTrials = !tsan;
    void* shared = mmap(nullptr, sizeof(TrialShared), PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANONYMOUS, -1, 0);
    if (shared == MAP_FAILED) {
        std::perror("mmap");
        return 2;
    }
    g_shared = new (shared) TrialShared();
    const Script script = mainScript();
    const Reference ref = renderReference(script);
    std::printf("uninterrupted run: %d blocks of %d frames, %zu events, master %.0f samples, rendered in %.2f s; payload %zu bytes at most, %zu bytes of journal slot\n",
                kReferenceBlocks, kBlock, script.size(), kMasterLen, ref.seconds, LoopJournal::kLargestPayload, SamplePool::kJournalSlotBytes);
    unsetKeepsToday(script, ref);
    const uint64_t published = freshFileChangesNothing(script, ref);
    naiveJournalIsCaught(script);
    killTrials(script, ref, published, tsan ? 8 : 24, g_cutTrials ? 12 : 0);
    if (g_cutTrials) chainTrials(script, published);
    silentLoopsComeBack();
    std::printf("%s: %d failures\n", failures ? "FAIL" : "PASS", failures);
    return failures ? 1 : 0;
}
