#include "sampler/sampler.h"

#include <algorithm>
#include <cstdio>
#include <vector>

namespace {

using aloop::Sampler;
using aloop::samplePool;

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

constexpr int kFrames = 64;
constexpr int kDrumFrames = 9000;
constexpr int kDrumChunks = 3;
constexpr int kPoolChunks = 32;
constexpr int kPlayBlocks = 200;
constexpr int kMaxStoreBlocks = 64;

void recordDrum(Sampler& s, int key, int value) {
    std::vector<int> out(kFrames, 0);
    std::vector<int> in(kFrames, value);
    s.pushEvent(Sampler::EV_REC_START, key, 0);
    s.renderInto(out.data(), kFrames);
    for (int done = 0; done < kDrumFrames; done += kFrames) s.captureBlock(in.data(), kFrames);
    s.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    s.renderInto(out.data(), kFrames);
}

long long renderSum(Sampler& s, int blocks) {
    std::vector<int> out(kFrames, 0);
    long long sum = 0;
    for (int b = 0; b < blocks; b++) {
        std::fill(out.begin(), out.end(), 0);
        s.renderInto(out.data(), kFrames);
        for (int v : out) sum += v;
    }
    return sum;
}

long long playPreset(Sampler& s, int slot) {
    s.pushEvent(Sampler::EV_PRESET_PLAY, slot, 0);
    return renderSum(s, kPlayBlocks);
}

int storePreset(Sampler& s, int slot, int key) {
    s.takePresetStoreResult(slot);
    s.pushEvent(Sampler::EV_PRESET_STORE, slot, key);
    std::vector<int> out(kFrames, 0);
    for (int b = 0; b < kMaxStoreBlocks; b++) {
        s.renderInto(out.data(), kFrames);
        const int result = s.takePresetStoreResult(slot);
        if (result != 0) return result;
    }
    return 0;
}

void storeCopiesAndPlaysBackTheRecording() {
    Sampler s;
    recordDrum(s, 0, 1000);
    expect(s.drumLoaded(0), "a recorded drum is loaded");
    const uint32_t freeBefore = samplePool().freeChunks();
    expect(storePreset(s, 2, 0) == 1, "a store with a free pool reports success");
    expect(s.presetFilled(2), "a successful store fills the slot");
    expect(samplePool().freeChunks() == freeBefore - kDrumChunks, "a stored copy takes its own chunks from the pool");
    expect(s.presetStoreCount() == 1 && s.presetStoreFailures() == 0, "the store counts one success and no failure");
    std::printf("INFO store copy time total %u us, longest block %u us, %d chunks\n",
                s.presetStoreLastUs(), s.presetStoreMaxBlockUs(), kDrumChunks);
    const long long first = playPreset(s, 2);
    expect(first != 0, "a stored drum plays audible samples");
    recordDrum(s, 0, 2000);
    const long long again = playPreset(s, 2);
    expect(again == first, "re-recording the drum does not change the stored copy");
    s.pushEvent(Sampler::EV_NOTE_ON, 48, 127);
    expect(renderSum(s, kPlayBlocks) != first, "the live drum has changed while the copy did not");
}

void storeCopiesOneChunkPerBlock() {
    Sampler s;
    recordDrum(s, 0, 1000);
    std::vector<int> out(kFrames, 0);
    s.takePresetStoreResult(5);
    s.pushEvent(Sampler::EV_PRESET_STORE, 5, 0);
    s.renderInto(out.data(), kFrames);
    s.renderInto(out.data(), kFrames);
    expect(s.takePresetStoreResult(5) == 0, "a store is not finished after two blocks of a three-chunk drum");
    s.renderInto(out.data(), kFrames);
    expect(s.takePresetStoreResult(5) == 1, "the third block finishes the three-chunk store");
    expect(s.presetStoreMaxBlockUs() <= s.presetStoreLastUs(), "the longest block copy is within the total copy time");
}

void secondStoreWaitsForTheFirst() {
    Sampler s;
    recordDrum(s, 0, 1000);
    std::vector<int> out(kFrames, 0);
    s.takePresetStoreResult(1);
    s.takePresetStoreResult(2);
    s.pushEvent(Sampler::EV_PRESET_STORE, 1, 0);
    s.renderInto(out.data(), kFrames);
    s.pushEvent(Sampler::EV_PRESET_STORE, 2, 0);
    s.renderInto(out.data(), kFrames);
    expect(s.takePresetStoreResult(2) == -1, "a store that arrives while another copies fails");
    int first = 0;
    for (int b = 0; b < kMaxStoreBlocks && first == 0; b++) {
        s.renderInto(out.data(), kFrames);
        first = s.takePresetStoreResult(1);
    }
    expect(first == 1, "the first store still completes");
}

void failedStoreKeepsPreviousCopy() {
    Sampler s;
    recordDrum(s, 0, 2000);
    expect(storePreset(s, 2, 0) == 1, "setup: slot 2 holds a copy");
    const long long kept = playPreset(s, 2);
    int failedSlots = 0;
    for (int slot : {0, 1, 3, 4, 5, 6, 7, 8, 9}) {
        if (storePreset(s, slot, 0) == -1) failedSlots++;
    }
    expect(failedSlots == 1, "exactly one store in the sweep fails when the pool runs out");
    expect(s.presetStoreFailures() == 1, "the failed store is counted in telemetry");
    expect(samplePool().freeChunks() < (uint32_t)kDrumChunks, "a failed store leaves no partial copy in the pool");
    expect(s.presetFilled(2), "a failed store leaves other filled slots alone");
    expect(playPreset(s, 2) == kept, "the slot that held a copy plays the same audio after the failure");
    expect(storePreset(s, 2, 0) == -1, "re-storing into a full pool fails");
    expect(s.presetFilled(2), "a failed re-store keeps the previous copy");
    expect(playPreset(s, 2) == kept, "a failed re-store keeps the previous audio");
    expect(s.presetStoreFailures() == 2, "both failed stores are counted");
}

void clearFreesChunks() {
    Sampler s;
    recordDrum(s, 0, 1000);
    const uint32_t freeBefore = samplePool().freeChunks();
    expect(storePreset(s, 4, 0) == 1, "setup: slot 4 holds a copy");
    s.pushEvent(Sampler::EV_PRESET_CLEAR, 4, 0);
    std::vector<int> out(kFrames, 0);
    s.renderInto(out.data(), kFrames);
    expect(!s.presetFilled(4), "a clear empties the slot");
    expect(samplePool().freeChunks() == freeBefore, "a clear returns the copy's chunks to the pool");
    expect(playPreset(s, 4) == 0, "a cleared slot plays nothing");
}

void clearDuringCopyCancelsIt() {
    Sampler s;
    recordDrum(s, 0, 1000);
    const uint32_t freeBefore = samplePool().freeChunks();
    std::vector<int> out(kFrames, 0);
    s.takePresetStoreResult(6);
    s.pushEvent(Sampler::EV_PRESET_STORE, 6, 0);
    s.renderInto(out.data(), kFrames);
    s.pushEvent(Sampler::EV_PRESET_CLEAR, 6, 0);
    s.renderInto(out.data(), kFrames);
    expect(!s.presetFilled(6), "a clear during a copy leaves the slot empty");
    expect(samplePool().freeChunks() == freeBefore, "a clear during a copy frees the partial copy");
    expect(s.takePresetStoreResult(6) == -1, "the cancelled copy reports no success");
    expect(storePreset(s, 6, 0) == 1, "a cancelled copy frees the store job for the next store");
}

void storeOfEmptyDrumFails() {
    Sampler s;
    expect(storePreset(s, 7, 5) == -1, "storing a key with no drum fails");
    expect(!s.presetFilled(7), "a failed store of an empty key fills nothing");
}

}

int main() {
    if (!samplePool().init(kPoolChunks * 4096 * sizeof(float))) {
        std::printf("FAIL pool init\n");
        return 1;
    }
    storeCopiesAndPlaysBackTheRecording();
    storeCopiesOneChunkPerBlock();
    secondStoreWaitsForTheFirst();
    failedStoreKeepsPreviousCopy();
    clearFreesChunks();
    clearDuringCopyCancelsIt();
    storeOfEmptyDrumFails();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}
