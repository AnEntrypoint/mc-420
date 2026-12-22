#include "sample_pool.h"
#include "loop_engine.h"
#include "sampler/sampler.h"

#include <algorithm>
#include <cerrno>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fcntl.h>
#include <set>
#include <string>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

using namespace aloop;

namespace {

constexpr size_t chunkSlotsFor(int samples) { return (size_t)((samples + SamplePool::kChunkMask) >> SamplePool::kChunkShift); }
constexpr size_t kIndexBytes = sizeof(uint32_t);
constexpr size_t kLoopChunkMaps = LoopEngine::kLoopers * chunkSlotsFor(LoopEngine::kMaxLen) * kIndexBytes;
constexpr size_t kStoredTakeChunkMaps = kLoopChunkMaps;
constexpr size_t kSamplerBankChunkMaps = (Sampler::BANKS + Sampler::STATE_SLOTS) *
    (chunkSlotsFor(Sampler::CHROM_MAX) + Sampler::NUM_DRUM * chunkSlotsFor(Sampler::DRUM_MAX)) * kIndexBytes;
constexpr size_t kPresetChunkMaps = Sampler::PRESET_COPIES * chunkSlotsFor(Sampler::DRUM_MAX) * kIndexBytes;
constexpr size_t kPlainStateAllowance = 64 * 1024;
constexpr size_t kEngineJournalBudget = kLoopChunkMaps + kStoredTakeChunkMaps + kSamplerBankChunkMaps + kPresetChunkMaps + kPlainStateAllowance;
static_assert(kEngineJournalBudget <= SamplePool::kJournalSlotBytes,
              "the default journal slot holds every loop, stored take, sampler bank and preset chunk map plus plain state");

constexpr size_t kPoolBytes = 256u * SamplePool::kChunkSamples * sizeof(float);
constexpr size_t kLargerPoolBytes = 2 * kPoolBytes;
constexpr size_t kStormSlotBytes = 4u << 20;
constexpr int kTestLoops = 3;
constexpr int kTestSlots = 10;
constexpr int kSilentSlotOfLoopOne = 4;
constexpr uint32_t kJournalFormat = 0x504f4f4cu;

struct TestLoop {
    int32_t length;
    int32_t slots;
    uint32_t chunk[kTestSlots];
};

struct TestJournal {
    uint32_t format;
    uint32_t loops;
    double tempo;
    double phase;
    TestLoop loop[kTestLoops];
};

int failures = 0;
std::string g_dir;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

std::string pathFor(const char* name) { return g_dir + "/" + name; }

float sampleFor(uint32_t loop, uint32_t i) {
    uint32_t h = (loop + 1u) * 0x9E3779B1u ^ i * 0x85EBCA77u;
    h ^= h >> 15;
    h *= 0x2C1B3C6Du;
    h ^= h >> 12;
    return (float)(h >> 8) / 8388608.0f - 1.0f;
}

bool sameBits(float a, float b) { return std::memcmp(&a, &b, sizeof a) == 0; }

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
    waitpid(pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}

struct HeldChild {
    pid_t pid = -1;
    int release = -1;
};

template <class Body>
HeldChild holdInChild(Body body) {
    int ready[2];
    int release[2];
    if (pipe(ready) != 0 || pipe(release) != 0) return HeldChild{};
    std::fflush(stdout);
    std::fflush(stderr);
    const pid_t pid = fork();
    if (pid == 0) {
        close(ready[0]);
        close(release[1]);
        failures = 0;
        SamplePool pool;
        body(pool);
        std::fflush(stdout);
        const char signalled = failures == 0 ? 'R' : 'F';
        if (write(ready[1], &signalled, 1) != 1) _exit(99);
        char go = 0;
        while (read(release[0], &go, 1) < 0 && errno == EINTR) {}
        std::fflush(stdout);
        _exit(failures);
    }
    close(ready[1]);
    close(release[0]);
    char got = 0;
    const bool ok = read(ready[0], &got, 1) == 1 && got == 'R';
    close(ready[0]);
    if (!ok) expect(false, "a holding child set itself up");
    return HeldChild{pid, release[1]};
}

int killChild(HeldChild& c) {
    kill(c.pid, SIGKILL);
    int status = 0;
    waitpid(c.pid, &status, 0);
    close(c.release);
    return WIFSIGNALED(status) ? WTERMSIG(status) : -1;
}

std::vector<uint8_t> readWholeFile(const std::string& path) {
    std::vector<uint8_t> bytes;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return bytes;
    uint8_t buf[65536];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) bytes.insert(bytes.end(), buf, buf + n);
    std::fclose(f);
    return bytes;
}

long findMarker(const std::string& path, const char* marker) {
    const std::vector<uint8_t> bytes = readWholeFile(path);
    const size_t len = std::strlen(marker);
    auto at = std::search(bytes.begin(), bytes.end(), marker, marker + len);
    return at == bytes.end() ? -1 : (long)(at - bytes.begin());
}

bool flipByte(const std::string& path, long offset) {
    const int fd = open(path.c_str(), O_RDWR);
    if (fd < 0) return false;
    uint8_t b = 0;
    bool ok = pread(fd, &b, 1, offset) == 1;
    b ^= 0xFF;
    ok = ok && pwrite(fd, &b, 1, offset) == 1;
    close(fd);
    return ok;
}

long long fileBytes(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (long long)st.st_size : -1;
}

long long fileAllocatedBytes(const std::string& path) {
    struct stat st;
    return stat(path.c_str(), &st) == 0 ? (long long)st.st_blocks * 512 : -1;
}

std::vector<uint8_t> markedPayload(const char* marker, uint8_t fill, size_t bytes) {
    std::vector<uint8_t> p(bytes, fill);
    std::memcpy(p.data(), marker, std::strlen(marker));
    return p;
}

bool payloadIs(const std::vector<uint8_t>& got, size_t bytes, const char* marker, uint8_t fill) {
    if (got.size() < bytes) return false;
    const size_t len = std::strlen(marker);
    if (std::memcmp(got.data(), marker, len) != 0) return false;
    for (size_t i = len; i < bytes; i++) if (got[i] != fill) return false;
    return true;
}

void writeLoops(PoolTrack (&track)[kTestLoops]) {
    std::vector<float> data((size_t)kTestSlots * SamplePool::kChunkSamples);
    const int lengthZero = 3 * SamplePool::kChunkSamples + SamplePool::kChunkSamples / 2;
    for (int i = 0; i < lengthZero; i++) data[(size_t)i] = sampleFor(0, (uint32_t)i);
    track[0].writeRange(0, data.data(), lengthZero);
    const int lengthOne = kTestSlots * SamplePool::kChunkSamples;
    for (int i = 0; i < lengthOne; i++) {
        const bool silent = (i >> SamplePool::kChunkShift) == kSilentSlotOfLoopOne;
        data[(size_t)i] = silent ? 0.0f : sampleFor(1, (uint32_t)i);
    }
    track[1].writeRange(0, data.data(), lengthOne);
    track[2].shareFrom(track[0]);
}

int loopLength(int loop) {
    return loop == 1 ? kTestSlots * SamplePool::kChunkSamples : 3 * SamplePool::kChunkSamples + SamplePool::kChunkSamples / 2;
}

float expectedSample(int loop, int i) {
    if (loop == 1) return (i >> SamplePool::kChunkShift) == kSilentSlotOfLoopOne ? 0.0f : sampleFor(1, (uint32_t)i);
    return sampleFor(0, (uint32_t)i);
}

void restartKeepsAdoptedLoops() {
    const std::string path = pathFor("restart");
    HeldChild writer = holdInChild([&](SamplePool& pool) {
        setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
        expect(pool.init(kPoolBytes), "writer: init with ALOOP_SHARED_POOL set");
        expect(pool.shared(), "writer: the pool is the shared file");
        expect(!pool.resumed() && pool.generation() == 1, "writer: a new file is a fresh pool at generation 1");
        expect(pool.recoveredJournalSequence() == 0, "writer: a fresh pool has no journal");
        uint32_t scratch[5];
        for (uint32_t& s : scratch) s = pool.acquire();
        PoolTrack track[kTestLoops];
        for (PoolTrack& t : track) t.reserve(&pool, kTestSlots * SamplePool::kChunkSamples);
        writeLoops(track);
        for (uint32_t s : scratch) pool.release(s);
        TestJournal j;
        std::memset(&j, 0, sizeof j);
        j.format = kJournalFormat;
        j.loops = kTestLoops;
        j.tempo = 123.5;
        j.phase = 0.375;
        for (int l = 0; l < kTestLoops; l++) {
            j.loop[l].length = loopLength(l);
            j.loop[l].slots = track[l].copyChunkMap(j.loop[l].chunk, kTestSlots);
        }
        expect(j.loop[1].slots == kTestSlots && j.loop[1].chunk[kSilentSlotOfLoopOne] == SamplePool::kNone,
               "writer: a silent chunk stays unallocated in the chunk map");
        expect(pool.publishJournal(&j, sizeof j), "writer: publish the journal naming the loops");
    });
    expect(killChild(writer) == SIGKILL, "the writer died by SIGKILL while holding the pool");

    const int reader = inChild([&] {
        setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
        SamplePool pool;
        expect(pool.init(kPoolBytes), "restart: init with ALOOP_SHARED_POOL set");
        expect(pool.shared() && pool.resumed(), "restart: the pool resumed the dead writer's file");
        expect(pool.generation() == 2, "restart: generation counts the second attach");
        expect(pool.recoveredJournalSequence() == 1, "restart: the journal's recovered sequence is reported at attach");
        expect(pool.freeChunks() == pool.totalChunks(), "restart: before adoption every chunk is free, as today");
        TestJournal j;
        const SamplePool::JournalRecovery rec = pool.recoverJournal(&j, sizeof j);
        expect(rec.found && rec.sequence == 1 && rec.bytes == sizeof j, "restart: the journal recovers whole");
        expect(j.format == kJournalFormat && j.loops == kTestLoops && j.tempo == 123.5 && j.phase == 0.375,
               "restart: plain engine state reads back");
        std::vector<uint32_t> adopted;
        std::set<uint32_t> distinct;
        for (int l = 0; l < kTestLoops; l++)
            for (int s = 0; s < j.loop[l].slots; s++)
                if (j.loop[l].chunk[s] != SamplePool::kNone) { adopted.push_back(j.loop[l].chunk[s]); distinct.insert(j.loop[l].chunk[s]); }
        expect(distinct.size() == 13 && adopted.size() == 17, "restart: 13 distinct chunks, 4 of them named twice by the shared loop");
        expect(pool.adopt(adopted.data(), adopted.size()), "restart: adopt the journal's chunks");
        expect(pool.freeChunks() == pool.totalChunks() - distinct.size(), "restart: freeChunks() == total - adopted");
        expect(!pool.adopt(adopted.data(), adopted.size()), "restart: a second adoption is refused");
        PoolTrack track[kTestLoops];
        bool rebuilt = true;
        for (int l = 0; l < kTestLoops; l++) {
            track[l].reserve(&pool, kTestSlots * SamplePool::kChunkSamples);
            rebuilt = rebuilt && track[l].adoptChunkMap(j.loop[l].chunk, j.loop[l].slots);
        }
        expect(rebuilt, "restart: each loop's track takes its adopted chunk map");
        long mismatches = 0;
        for (int l = 0; l < kTestLoops; l++) {
            const int source = l == 2 ? 0 : l;
            for (int i = 0; i < loopLength(l); i++)
                if (!sameBits(track[l].read(i), expectedSample(source, i))) mismatches++;
        }
        expect(mismatches == 0, "restart: every sample of every loop matches what the dead writer recorded");
        std::vector<uint32_t> fresh;
        for (uint32_t c; (c = pool.acquire()) != SamplePool::kNone;) fresh.push_back(c);
        bool disjoint = true;
        for (uint32_t c : fresh) if (distinct.count(c)) disjoint = false;
        expect(disjoint && fresh.size() == pool.totalChunks() - distinct.size(), "restart: acquire never hands out an adopted chunk");
        for (uint32_t c : fresh) pool.release(c);
        const uint32_t beforeClear = pool.freeChunks();
        track[2].clear();
        expect(pool.freeChunks() == beforeClear, "restart: releasing the shared loop keeps chunks its partner still owns");
        track[0].clear();
        expect(pool.freeChunks() == beforeClear + 4, "restart: the partner's release frees them");
        track[1].clear();
        expect(pool.freeChunks() == pool.totalChunks(), "restart: clearing every loop frees every chunk");
        return failures;
    });
    expect(reader == 0, "a fresh process attaches, recovers, adopts and plays the same loops");
}

void killSelfOnFault(int) { kill(getpid(), SIGKILL); }

void tornPublishFallsBack() {
    const std::string path = pathFor("torn");
    const size_t payloadBytes = 64 * 1024;
    const int first = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes, false, kStormSlotBytes);
        const std::vector<uint8_t> a = markedPayload("PAYLOAD-A-MARKER", 'a', payloadBytes);
        const std::vector<uint8_t> b = markedPayload("PAYLOAD-B-MARKER", 'b', payloadBytes);
        expect(pool.shared() && pool.publishJournal(a.data(), a.size()) && pool.publishJournal(b.data(), b.size()),
               "torn: two whole publishes fill both slots");
        const size_t page = (size_t)sysconf(_SC_PAGESIZE);
        const size_t readable = 8 * page;
        const size_t guard = 16 * page;
        uint8_t* area = static_cast<uint8_t*>(mmap(nullptr, readable + guard, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        std::memset(area, 'c', readable);
        std::memcpy(area, "PAYLOAD-C-MARKER", 16);
        mprotect(area + readable, guard, PROT_NONE);
        struct sigaction sa;
        std::memset(&sa, 0, sizeof sa);
        sa.sa_handler = killSelfOnFault;
        sigaction(SIGSEGV, &sa, nullptr);
        sigaction(SIGBUS, &sa, nullptr);
        pool.publishJournal(area, readable + guard / 2);
        expect(false, "torn: the third publish was cut by SIGKILL");
        return failures;
    });
    expect(first == 128 + SIGKILL, "torn: the writer died by SIGKILL inside its third publish, while copying the payload");

    const int after = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes, false, kStormSlotBytes);
        std::vector<uint8_t> got(kStormSlotBytes);
        const SamplePool::JournalRecovery rec = pool.recoverJournal(got.data(), got.size());
        expect(pool.resumed() && pool.recoveredJournalSequence() == 2, "torn: the restart reports the previous sequence");
        expect(rec.found && rec.sequence == 2 && rec.bytes == payloadBytes && payloadIs(got, payloadBytes, "PAYLOAD-B-MARKER", 'b'),
               "torn: the torn slot falls back to the previous whole publish");
        return failures;
    });
    expect(after == 0, "a torn publish recovers the publish before it");

    const long bMarker = findMarker(path, "PAYLOAD-B-MARKER");
    expect(bMarker >= 0 && flipByte(path, bMarker + 3), "torn: corrupt one byte of the surviving slot");
    const int bothBad = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes, false, kStormSlotBytes);
        std::vector<uint8_t> got(kStormSlotBytes);
        const SamplePool::JournalRecovery rec = pool.recoverJournal(got.data(), got.size());
        expect(pool.resumed() && !rec.found && pool.recoveredJournalSequence() == 0,
               "torn: with B corrupt nothing recovers, so the cut publish had already invalidated A's slot");
        expect(pool.adopt(nullptr, 0) && pool.freeChunks() == pool.totalChunks(), "torn: with nothing to adopt the pool is empty");
        const std::vector<uint8_t> d = markedPayload("PAYLOAD-D-MARKER", 'd', 1000);
        expect(pool.publishJournal(d.data(), d.size()), "torn: publishing works again after two bad slots");
        return failures;
    });
    expect(bothBad == 0, "two bad slots give an empty recovery");
    const int again = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes, false, kStormSlotBytes);
        std::vector<uint8_t> got(kStormSlotBytes);
        const SamplePool::JournalRecovery rec = pool.recoverJournal(got.data(), got.size());
        expect(rec.found && rec.bytes == 1000 && payloadIs(got, 1000, "PAYLOAD-D-MARKER", 'd'), "torn: the new publish recovers");
        return failures;
    });
    expect(again == 0, "a publish after two bad slots recovers on the next restart");
}

void killStormNeverRecoversATornSlot() {
    const std::string path = pathFor("storm");
    const size_t words = kStormSlotBytes / sizeof(uint64_t);
    constexpr uint64_t kPublishing = 1ull << 63;
    constexpr int kRounds = 24;
    uint32_t rng = 12345;
    int insidePublish = 0;
    int betweenPublishes = 0;
    int bad = 0;
    for (int round = 0; round < kRounds; round++) {
        int fromWriter[2];
        if (pipe(fromWriter) != 0) { expect(false, "storm: pipe"); return; }
        std::fflush(stdout);
        const pid_t pid = fork();
        if (pid == 0) {
            close(fromWriter[0]);
            SamplePool pool;
            pool.initShared(path.c_str(), kPoolBytes, false, kStormSlotBytes);
            if (!pool.shared()) _exit(3);
            std::vector<uint64_t> body[2] = {std::vector<uint64_t>(words), std::vector<uint64_t>(words)};
            for (size_t i = 0; i < words; i++) { body[0][i] = 0x5555555555555555ull ^ i; body[1][i] = 0xAAAAAAAAAAAAAAAAull ^ i; }
            uint64_t seq = pool.recoveredJournalSequence();
            if (write(fromWriter[1], &seq, sizeof seq) != (ssize_t)sizeof seq) _exit(4);
            for (;;) {
                seq++;
                std::vector<uint64_t>& b = body[seq & 1];
                b[0] = seq;
                b[words - 1] = seq;
                const uint64_t starting = seq | kPublishing;
                if (write(fromWriter[1], &starting, sizeof starting) != (ssize_t)sizeof starting) _exit(5);
                pool.publishJournal(b.data(), kStormSlotBytes);
                if (write(fromWriter[1], &seq, sizeof seq) != (ssize_t)sizeof seq) _exit(5);
            }
        }
        close(fromWriter[1]);
        uint64_t lastMessage = 0;
        if (read(fromWriter[0], &lastMessage, sizeof lastMessage) != (ssize_t)sizeof lastMessage) { expect(false, "storm: writer started"); close(fromWriter[0]); return; }
        rng = rng * 1103515245u + 12345u;
        usleep(2000 + (rng >> 16) % 40000);
        kill(pid, SIGKILL);
        int status = 0;
        waitpid(pid, &status, 0);
        for (uint64_t got = 0; read(fromWriter[0], &got, sizeof got) == (ssize_t)sizeof got;) lastMessage = got;
        close(fromWriter[0]);
        if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGKILL) { bad++; continue; }
        const bool cutInsidePublish = (lastMessage & kPublishing) != 0;
        const uint64_t lastWhole = cutInsidePublish ? (lastMessage & ~kPublishing) - 1 : lastMessage;
        const int verdict = inChild([&] {
            SamplePool pool;
            pool.initShared(path.c_str(), kPoolBytes, false, kStormSlotBytes);
            std::vector<uint64_t> b(words);
            const SamplePool::JournalRecovery rec = pool.recoverJournal(b.data(), kStormSlotBytes);
            if (!rec.found) return lastWhole == 0 ? 0 : 10;
            if (rec.bytes != kStormSlotBytes) return 11;
            if (b[0] != rec.sequence || b[words - 1] != rec.sequence) return 12;
            const uint64_t pattern = (rec.sequence & 1) ? 0xAAAAAAAAAAAAAAAAull : 0x5555555555555555ull;
            for (size_t i = 1; i + 1 < words; i++) if (b[i] != (pattern ^ i)) return 13;
            const bool cutPublishFinished = cutInsidePublish && rec.sequence == lastWhole + 1;
            return rec.sequence == lastWhole || cutPublishFinished ? 0 : 14;
        });
        if (verdict != 0) bad++;
        else if (cutInsidePublish) insidePublish++;
        else betweenPublishes++;
    }
    std::printf("storm: %d SIGKILLs during back-to-back 4 MiB publishes, %d inside a publish and %d between, %d recovered anything but the last whole publish\n",
                kRounds, insidePublish, betweenPublishes, bad);
    expect(insidePublish > 0, "storm: some SIGKILLs landed inside a publish");
    expect(bad == 0, "storm: every recovery after a random SIGKILL is the last whole publish, never a torn one");
}

void corruptJournalByteGivesEmptyRecovery() {
    const std::string path = pathFor("corrupt");
    const int writer = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes);
        const std::vector<uint8_t> one = markedPayload("JOURNAL-ONE-MARK", '1', 4096);
        const std::vector<uint8_t> two = markedPayload("JOURNAL-TWO-MARK", '2', 4096);
        const uint32_t c = pool.acquire();
        pool.chunk(c)[7] = 0.25f;
        expect(c == 0 && pool.publishJournal(one.data(), one.size()) && pool.publishJournal(two.data(), two.size()),
               "corrupt: two publishes and one written chunk");
        return failures;
    });
    expect(writer == 0, "corrupt: writer exits cleanly");

    expect(flipByte(path, findMarker(path, "JOURNAL-TWO-MARK") + 2), "corrupt: flip one byte of the newest slot");
    const int newestBad = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes);
        std::vector<uint8_t> got(SamplePool::kJournalSlotBytes);
        const SamplePool::JournalRecovery rec = pool.recoverJournal(got.data(), got.size());
        expect(rec.found && rec.sequence == 1 && payloadIs(got, 4096, "JOURNAL-ONE-MARK", '1'), "corrupt: a bad newest slot falls back to the older one");
        expect(pool.chunk(0)[7] == 0.25f, "corrupt: chunk data survives a clean exit too");
        return failures;
    });
    expect(newestBad == 0, "a corrupt newest slot recovers the older slot");

    expect(flipByte(path, findMarker(path, "JOURNAL-ONE-MARK") + 2), "corrupt: flip one byte of the older slot too");
    const int bothBad = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes);
        std::vector<uint8_t> got(SamplePool::kJournalSlotBytes);
        const SamplePool::JournalRecovery rec = pool.recoverJournal(got.data(), got.size());
        expect(pool.resumed() && !rec.found && pool.recoveredJournalSequence() == 0, "corrupt: two corrupt slots give an empty recovery");
        return failures;
    });
    expect(bothBad == 0, "a corrupted journal byte in each slot gives an empty recovery");

    expect(flipByte(path, 8), "corrupt: flip one byte of the header's layout");
    const int headerBad = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes);
        expect(pool.shared() && !pool.resumed() && pool.generation() == 1, "corrupt: a bad header re-creates the file as a fresh pool");
        expect(pool.chunk(0)[7] == 0.0f, "corrupt: a re-created file comes back zeroed");
        return failures;
    });
    expect(headerBad == 0, "a corrupt header re-creates the pool");
}

void sizeOrLayoutChangeRecreates() {
    const std::string path = pathFor("resize");
    const int small = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes);
        const uint32_t c = pool.acquire();
        pool.chunk(c)[0] = 0.5f;
        const uint32_t journal = 7;
        expect(pool.shared() && pool.totalChunks() == 256 && pool.publishJournal(&journal, sizeof journal), "resize: a 256-chunk pool with a journal");
        return failures;
    });
    expect(small == 0, "resize: the small pool is written");
    const long long smallBytes = fileBytes(path);
    const int larger = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kLargerPoolBytes);
        uint32_t journal = 0;
        expect(pool.shared() && !pool.resumed() && pool.generation() == 1 && pool.totalChunks() == 512, "resize: a different size is a fresh pool");
        expect(!pool.recoverJournal(&journal, sizeof journal).found && pool.recoveredJournalSequence() == 0, "resize: the old journal is gone");
        expect(pool.chunk(0)[0] == 0.0f, "resize: the re-created file's chunks are zero");
        return failures;
    });
    expect(larger == 0, "a different pool size re-creates the file");
    expect(fileBytes(path) > smallBytes, "resize: the file grew to the new size");
    const int same = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kLargerPoolBytes);
        expect(pool.resumed() && pool.generation() == 2, "resize: the same size resumes");
        return failures;
    });
    expect(same == 0, "resize: attaching again with the same size resumes");
    const int slot = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kLargerPoolBytes, false, 128 * 1024);
        expect(pool.shared() && !pool.resumed() && pool.journalSlotBytes() == 128 * 1024, "resize: a different journal slot size re-creates the file");
        return failures;
    });
    expect(slot == 0, "a different journal layout re-creates the file");
}

void secondOwnerFallsBackToPrivate() {
    const std::string path = pathFor("owner");
    HeldChild owner = holdInChild([&](SamplePool& pool) {
        pool.initShared(path.c_str(), kPoolBytes);
        const uint32_t c = pool.acquire();
        pool.chunk(c)[1] = 0.75f;
        const uint32_t journal = c;
        expect(pool.shared() && pool.publishJournal(&journal, sizeof journal), "owner: the first process owns the file");
        SamplePool same;
        same.initShared(path.c_str(), kPoolBytes);
        expect(!same.shared() && same.totalChunks() == 256, "owner: a second pool in the same process falls back to private memory");
    });
    const int second = inChild([&] {
        SamplePool pool;
        expect(pool.initShared(path.c_str(), kPoolBytes), "second: init succeeds while the owner lives");
        expect(!pool.shared() && !pool.resumed() && pool.generation() == 0, "second: it falls back to a private pool");
        expect(pool.chunk(0)[1] == 0.0f, "second: its private chunks are not the owner's");
        PoolTrack t;
        t.reserve(&pool, 2 * SamplePool::kChunkSamples);
        expect(t.write(5000, 0.5f) && t.read(5000) == 0.5f && pool.freeChunks() == pool.totalChunks() - 1, "second: the private pool works as today");
        uint32_t journal = 0;
        expect(!pool.publishJournal(&journal, sizeof journal) && !pool.recoverJournal(&journal, sizeof journal).found,
               "second: a private pool has no journal");
        return failures;
    });
    expect(second == 0, "a second process attaching while the first is alive falls back to private memory");
    expect(killChild(owner) == SIGKILL, "owner: killed");
    const int third = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes);
        uint32_t journal = SamplePool::kNone;
        expect(pool.shared() && pool.resumed() && pool.generation() == 2, "third: the dead owner's lock is gone, the pool resumes");
        expect(pool.recoverJournal(&journal, sizeof journal).found && pool.chunk(journal)[1] == 0.75f, "third: the owner's data is there");
        return failures;
    });
    expect(third == 0, "the kernel drops the owner's lock when it dies");
}

void unsetVariableKeepsTodaysPool() {
    const std::string path = pathFor("variable");
    const int unset = inChild([&] {
        unsetenv(SamplePool::kSharedPathVariable);
        SamplePool pool;
        expect(pool.init(kPoolBytes) && !pool.shared() && !pool.resumed() && pool.generation() == 0, "unset: init gives a private pool");
        expect(pool.totalChunks() == 256 && pool.freeChunks() == 256 && pool.journalSlotBytes() == 0, "unset: size and free count as before");
        const uint32_t a = pool.acquire();
        const uint32_t b = pool.acquire();
        expect(a == 0 && b == 1 && pool.freeChunks() == 254, "unset: chunks come out in order as before");
        pool.release(a);
        expect(pool.acquire() == 0, "unset: a released chunk is reused first as before");
        expect(fileBytes(path) < 0, "unset: no file is created");
        setenv(SamplePool::kSharedPathVariable, "", 1);
        expect(pool.init(kPoolBytes) && !pool.shared() && fileBytes(path) < 0, "empty: an empty variable is the same as unset");
        setenv(SamplePool::kSharedPathVariable, path.c_str(), 1);
        expect(pool.init(kPoolBytes) && pool.shared() && fileBytes(path) > 0, "set: the variable opts in to the shared file");
        pool.destroy();
        expect(pool.init(kPoolBytes) && pool.shared() && pool.resumed() && pool.generation() == 2, "set: destroy releases the lock for the next init");
        return failures;
    });
    expect(unset == 0, "ALOOP_SHARED_POOL unset leaves the pool as before");
}

void adoptionChecksItsInput() {
    const int code = inChild([&] {
        SamplePool pool;
        pool.initShared("", kPoolBytes);
        const uint32_t outOfRange[] = {3, pool.totalChunks()};
        expect(!pool.adopt(outOfRange, 2) && pool.freeChunks() == pool.totalChunks(), "adopt: an index past the pool adopts nothing");
        const uint32_t list[] = {9, 9, SamplePool::kNone, 4};
        expect(pool.adopt(list, 4) && pool.freeChunks() == pool.totalChunks() - 2, "adopt: kNone is skipped, a repeat is a second owner");
        pool.release(9);
        expect(pool.freeChunks() == pool.totalChunks() - 2, "adopt: one release of a twice-adopted chunk keeps it");
        pool.release(9);
        pool.release(4);
        expect(pool.freeChunks() == pool.totalChunks(), "adopt: the last owner's release frees it");
        PoolTrack t;
        t.reserve(&pool, 2 * SamplePool::kChunkSamples);
        const uint32_t tooMany[] = {1, 2, 3};
        const uint32_t pastPool[] = {pool.totalChunks()};
        expect(!t.adoptChunkMap(tooMany, 3) && !t.adoptChunkMap(pastPool, 1), "adopt: a track refuses a map longer than itself or past the pool");
        const uint32_t fine[] = {SamplePool::kNone, 6};
        expect(t.adoptChunkMap(fine, 2) && t.chunksHeld() == 1 && !t.adoptChunkMap(fine, 2), "adopt: a track adopts once while empty");
        uint32_t out[1];
        expect(t.copyChunkMap(out, 1) == -1, "adopt: copyChunkMap refuses a short buffer");
        return failures;
    });
    expect(code == 0, "adoption validates its input");
}

void journalLimits() {
    const std::string path = pathFor("limits");
    const int code = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes);
        std::vector<uint8_t> big(SamplePool::kJournalSlotBytes + 1, 1);
        expect(!pool.publishJournal(big.data(), big.size()), "limits: a payload larger than the slot is refused");
        expect(pool.publishJournal(big.data(), SamplePool::kJournalSlotBytes), "limits: a payload of exactly the slot fits");
        uint8_t small[16];
        expect(!pool.recoverJournal(small, sizeof small).found, "limits: recovery into a short buffer copies nothing");
        expect(pool.publishJournal(nullptr, 0) && pool.recoverJournal(small, sizeof small).found, "limits: an empty publish is a valid record");
        return failures;
    });
    expect(code == 0, "journal limits");
}

void populateReservesTheSharedFile() {
    const std::string path = pathFor("populate");
    const int code = inChild([&] {
        SamplePool pool;
        pool.initShared(path.c_str(), kPoolBytes);
        const uint32_t c = pool.acquire();
        pool.chunk(c)[100] = -0.5f;
        pool.populate();
        std::printf("populate: mlock of the shared mapping %s here\n", pool.locked() ? "succeeded" : "was refused (RLIMIT_MEMLOCK)");
        expect(fileAllocatedBytes(path) >= fileBytes(path), "populate: every page of the shared file is reserved, so no write can fault for lack of room");
        expect(pool.chunk(c)[100] == -0.5f, "populate: data written before populate stays");
        return failures;
    });
    expect(code == 0, "populate reserves and locks the shared mapping");
}

}

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IOLBF, 0);
    unsetenv(SamplePool::kSharedPathVariable);
    if (argc > 1) {
        g_dir = argv[1];
    } else {
        char templ[] = "/tmp/pool-restart-XXXXXX";
        if (!mkdtemp(templ)) { std::perror("mkdtemp"); return 2; }
        g_dir = templ;
    }
    std::printf("journal slot %zu bytes; the engine's chunk maps and plain state need at most %zu\n",
                SamplePool::kJournalSlotBytes, kEngineJournalBudget);
    restartKeepsAdoptedLoops();
    tornPublishFallsBack();
    killStormNeverRecoversATornSlot();
    corruptJournalByteGivesEmptyRecovery();
    sizeOrLayoutChangeRecreates();
    secondOwnerFallsBackToPrivate();
    unsetVariableKeepsTodaysPool();
    adoptionChecksItsInput();
    journalLimits();
    populateReservesTheSharedFile();
    std::printf("pool-restart: %s (%d failures)\n", failures == 0 ? "PASS" : "FAIL", failures);
    return failures == 0 ? 0 : 1;
}
