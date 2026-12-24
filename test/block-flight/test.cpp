#include "dsp/block_flight.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <initializer_list>

namespace {

using aloop::BlockMark;
using aloop::BlockRecord;
using aloop::BlockTimes;
using aloop::StateSum;

constexpr int kRate = 48000, kFrames = 64, kBlocksPerSecond = kRate / kFrames;
int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

bool faulty(const char* name) {
    const char* wanted = std::getenv("BLOCK_FLIGHT_FAULT");
    return wanted && std::strcmp(wanted, name) == 0;
}

BlockTimes times(uint32_t work, uint32_t cpu, uint32_t late) {
    BlockTimes t;
    t.workMicros = work;
    t.cpuMicros = cpu;
    t.lateMicros = late;
    return t;
}

BlockTimes throughTheRecord(const BlockTimes& t) {
    uint8_t said[8];
    t.write(said);
    if (faulty("lost-bit")) said[4] ^= 0x20;
    return BlockTimes::read(said);
}

struct Player {
    BlockRecord record;
    uint64_t block = 0;

    Player() { record.configure(kRate, kFrames); }
    BlockTimes one(uint32_t work, uint32_t cpu, uint32_t late) {
        BlockTimes t = times(work, cpu, late);
        record.observe(t, block++ * kFrames);
        return t;
    }
    int quietSeconds(int seconds) {
        int told = 0;
        for (int i = 0; i < seconds * kBlocksPerSecond; i++) {
            BlockTimes t = times(faulty("never-quiet") ? 1200 : 400, 390, 20);
            told += record.observe(t, block++ * kFrames) ? 1 : 0;
        }
        return told;
    }
};

}

int main() {
    bool same = true;
    for (const uint32_t work : { 0u, 1u, 736u, 1333u, 8191u })
        for (const uint32_t late : { 0u, 5u, 8191u })
            for (const int marks : { 0, 1, 256, 511 }) {
                BlockTimes t = times(work, work / 2, late);
                t.pressesWritten = (uint16_t)(65535u - work);
                t.marks = (uint16_t)marks;
                const BlockTimes back = throughTheRecord(t);
                same = same && back.workMicros == t.workMicros && back.cpuMicros == t.cpuMicros && back.lateMicros == t.lateMicros
                    && back.pressesWritten == t.pressesWritten && back.marks == t.marks;
            }
    expect(same, "a block's times, presses and marks come back from the record as they went in");

    const BlockTimes stall = throughTheRecord(times(faulty("wraps") ? 90000u & BlockTimes::kMostMicros : 90000u, 700, 100000u));
    expect(stall.workMicros == BlockTimes::kMostMicros && stall.lateMicros == BlockTimes::kMostMicros && stall.cpuMicros == 700, "a stall longer than the record can say reads as the longest, never as a short block");
    expect(stall.heldUpMicros() == BlockTimes::kMostMicros - 700, "time the block waited for the processor is told apart from its own work");

    Player p;
    const int told = p.quietSeconds(3);
    expect(told == 3, "one second of blocks ends once a second");
    const uint64_t longFrame = p.block * kFrames;
    const BlockTimes over = p.one(1500, 900, 600);
    expect(over.marked(BlockMark::RanOver) && p.record.told().ranOver == 1, "a block longer than its own sound is marked and counted");
    const BlockTimes within = p.one(p.record.allowedMicros(), 900, 0);
    expect(!within.marked(BlockMark::RanOver) && p.record.told().ranOver == 1, "a block exactly as long as its sound is not");
    p.quietSeconds(58);
    expect(p.record.told().lastMinute.workMicros == 1500 && p.record.told().lastMinute.frame == longFrame && p.record.told().latestStartLastMinute == 600, "the longest block of the last minute is kept with its moment for the whole minute");
    p.quietSeconds(2);
    expect(p.record.told().lastMinute.workMicros == 400 && p.record.told().latestStartLastMinute == 20, "and is forgotten when the minute is over");
    expect(p.record.told().sinceStart.workMicros == 1500 && p.record.told().sinceStart.cpuMicros == 900 && p.record.told().sinceStart.frame == longFrame && p.record.told().latestStartMicros == 600, "the longest since the start stays");

    StateSum a, b, c;
    for (uint32_t v = 0; v < 8; v++) {
        a.add(v * 4801u);
        b.add(v * 4801u);
        c.add(v * 4801u + (v == 5 && !faulty("blind-sum") ? 1u : 0u));
    }
    expect(a.hash() == b.hash() && a.hash() != c.hash(), "the sum of the state is the same for the same state and another when one loop is one sample off");
    float sound[kFrames];
    for (int i = 0; i < kFrames; i++) sound[i] = i % 2 ? 0.25f : -0.25f;
    a.addSound(sound, kFrames);
    uint8_t said[8];
    a.write(said);
    float level = 0.0f;
    std::memcpy(&level, said + 4, sizeof level);
    expect(level == 0.25f, "the level of the second's sound lies beside the sum");

    std::printf("%s\n", failures ? "block-flight: FAILED" : "block-flight: ok");
    return failures ? 1 : 0;
}
