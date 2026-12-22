#include "link/link_snapshot.h"

#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <thread>

namespace {
int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

aloop::LinkSnapshot snapshotNumbered(int64_t k) {
    aloop::LinkSnapshot s;
    s.bpm = 60.0 + (double)(k % 1000);
    s.beat = (double)k * 0.25;
    s.synced = (k & 1) != 0;
    s.phaseValid = true;
    s.beatPhaseMicroBeats = k * 3;
    s.quantumMicroBeats = k * 5;
    s.loopPhaseMicroBeats = k * 7;
    s.loopQuantumBeats = (double)k * 0.5;
    s.captureMicros = k * 1000 + 17;
    s.isPlaying = (k & 2) != 0;
    s.peerCount = (int)(k % 97);
    s.weOwnTempo = (k & 4) != 0;
    s.rebaseSeq = (int)(k & 0x7fffffff);
    return s;
}

bool numberedConsistently(const aloop::LinkSnapshot& s) {
    if (!s.phaseValid) return s.captureMicros == 0 && s.beat == 0.0;
    const int64_t k = (s.captureMicros - 17) / 1000;
    const aloop::LinkSnapshot expected = snapshotNumbered(k);
    return s.captureMicros == expected.captureMicros && s.beat == expected.beat && s.bpm == expected.bpm
        && s.synced == expected.synced && s.beatPhaseMicroBeats == expected.beatPhaseMicroBeats
        && s.quantumMicroBeats == expected.quantumMicroBeats && s.loopPhaseMicroBeats == expected.loopPhaseMicroBeats
        && s.loopQuantumBeats == expected.loopQuantumBeats && s.isPlaying == expected.isPlaying
        && s.peerCount == expected.peerCount && s.weOwnTempo == expected.weOwnTempo && s.rebaseSeq == expected.rebaseSeq;
}

class DoubleBufferBeforeTheSeqlock {
public:
    void write(const aloop::LinkSnapshot& s) {
        const unsigned next = active_.load(std::memory_order_relaxed) ^ 1u;
        buffers_[next] = s;
        active_.store(next, std::memory_order_release);
    }
    aloop::LinkSnapshot read() const { return buffers_[active_.load(std::memory_order_acquire)]; }

private:
    std::atomic<unsigned> active_{0};
    aloop::LinkSnapshot buffers_[2];
};

constexpr int64_t kMicrosBetweenPairs = 20;

struct Tally {
    long reads = 0;
    long torn = 0;
    long fallbacks = 0;
    long writes = 0;
};

template <class Publish, class Read>
Tally pairedPublishesAgainstReaders(Publish publish, Read read, int64_t forMicros) {
    std::atomic<bool> running{true};
    std::atomic<long> reads{0};
    std::atomic<long> torn{0};
    std::atomic<long> fallbacks{0};
    std::atomic<long> writes{0};
    auto reader = [&] {
        long localReads = 0;
        long localTorn = 0;
        long localFallbacks = 0;
        while (running.load(std::memory_order_relaxed)) {
            aloop::LinkSnapshot s;
            if (!read(s)) { localFallbacks++; continue; }
            localReads++;
            if (!numberedConsistently(s)) localTorn++;
        }
        reads.fetch_add(localReads);
        torn.fetch_add(localTorn);
        fallbacks.fetch_add(localFallbacks);
    };
    std::thread audio(reader);
    std::thread clock(reader);
    int64_t k = 1;
    const int64_t until = monotonicMicros() + forMicros;
    int64_t now = monotonicMicros();
    while (now < until) {
        publish(snapshotNumbered(k++));
        publish(snapshotNumbered(k++));
        const int64_t nextPair = monotonicMicros() + kMicrosBetweenPairs;
        while ((now = monotonicMicros()) < nextPair) {}
    }
    running.store(false);
    audio.join();
    clock.join();
    writes.store(k - 1);
    return Tally{reads.load(), torn.load(), fallbacks.load(), writes.load()};
}

void report(const char* name, const Tally& t) {
    std::printf("%s: %ld paired writes, %ld consistent-or-torn reads, %ld torn, %ld reads gave up after %d attempts\n",
                name, t.writes, t.reads, t.torn, t.fallbacks, aloop::SeqlockCell<aloop::LinkSnapshot>::kReadAttempts);
}
}

int main(int argc, char** argv) {
    const bool referenceToo = argc > 1 && std::strcmp(argv[1], "--reference-double-buffer") == 0;

    aloop::SeqlockCell<aloop::LinkSnapshot> fresh;
    aloop::LinkSnapshot initial;
    initial.bpm = 0.0;
    check(fresh.tryRead(initial) && initial.bpm == 120.0 && !initial.phaseValid, "a cell never written reads the default snapshot");

    aloop::SeqlockCell<aloop::LinkSnapshot> cell;
    const Tally seqlock = pairedPublishesAgainstReaders(
        [&cell](const aloop::LinkSnapshot& s) { cell.writeExclusive(s); },
        [&cell](aloop::LinkSnapshot& s) { return cell.tryRead(s); },
        1500000);
    report("seqlock", seqlock);
    check(seqlock.reads > 10000 && seqlock.writes > 10000, "readers and the writer overlapped");
    check(seqlock.fallbacks < seqlock.reads, "most reads find no publish in progress");
    check(seqlock.torn == 0, "no read returned fields from two different publishes");
    check(cell.publishedWrites() == (uint32_t)(seqlock.writes + 1), "every publish counted once");

    if (referenceToo) {
        DoubleBufferBeforeTheSeqlock before;
        const Tally doubleBuffer = pairedPublishesAgainstReaders(
            [&before](const aloop::LinkSnapshot& s) { before.write(s); },
            [&before](aloop::LinkSnapshot& s) { s = before.read(); return true; },
            1500000);
        report("double buffer before the seqlock", doubleBuffer);
        check(doubleBuffer.torn > 0, "the same readers do catch torn reads from the double buffer the seqlock replaced");
    }

    std::printf("%s\n", failures == 0 ? "snapshot-cell: PASS" : "snapshot-cell: FAIL");
    return failures == 0 ? 0 : 1;
}
