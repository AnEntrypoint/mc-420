#include "sampler/sampler.h"

#include <algorithm>
#include <cmath>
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
    std::vector<float> out(kFrames, 0.0f);
    std::vector<int> in(kFrames, value);
    s.pushEvent(Sampler::EV_REC_START, key, 0);
    s.renderInto(out.data(), kFrames);
    for (int done = 0; done < kDrumFrames; done += kFrames) s.captureBlock(in.data(), kFrames);
    s.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    s.renderInto(out.data(), kFrames);
}

void renderOut(Sampler& s, std::vector<float>& out, int blocks) {
    for (int b = 0; b < blocks; b++) {
        out.resize(out.size() + kFrames, 0.0f);
        s.renderInto(out.data() + out.size() - kFrames, kFrames);
    }
}

double renderSum(Sampler& s, int blocks) {
    std::vector<float> out;
    renderOut(s, out, blocks);
    double sum = 0.0;
    for (const float v : out) sum += v;
    return sum;
}

double largestStepLsb(const std::vector<float>& x, size_t from, size_t to) {
    double step = 0.0;
    for (size_t i = from + 1; i < to && i < x.size(); i++) step = std::max(step, 32768.0 * std::fabs((double)x[i] - (double)x[i - 1]));
    return step;
}

double playPreset(Sampler& s, int slot) {
    s.pushEvent(Sampler::EV_PRESET_PLAY, slot, 0);
    return renderSum(s, kPlayBlocks);
}

int storePreset(Sampler& s, int slot, int key) {
    s.takePresetStoreResult(slot);
    s.pushEvent(Sampler::EV_PRESET_STORE, slot, key);
    std::vector<float> out(kFrames, 0.0f);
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
    expect(samplePool().freeChunks() == freeBefore, "a store shares the drum's chunks and takes none from the pool");
    expect(s.presetStoreCount() == 1 && s.presetStoreFailures() == 0, "the store counts one success and no failure");
    std::printf("INFO store copy time total %u us, longest block %u us, %d chunks\n",
                s.presetStoreLastUs(), s.presetStoreMaxBlockUs(), kDrumChunks);
    const double first = playPreset(s, 2);
    expect(first != 0, "a stored drum plays audible samples");
    recordDrum(s, 0, 2000);
    const double again = playPreset(s, 2);
    expect(again == first, "re-recording the drum does not change the stored copy");
    s.pushEvent(Sampler::EV_NOTE_ON, 48, 127);
    expect(renderSum(s, kPlayBlocks) != first, "the live drum has changed while the copy did not");
}

void failedStoreKeepsPreviousDrum() {
    Sampler s;
    recordDrum(s, 0, 2000);
    expect(storePreset(s, 2, 0) == 1, "setup: slot 2 holds a drum");
    const double kept = playPreset(s, 2);
    expect(storePreset(s, 2, 9) == -1, "storing a key with no drum over a filled slot fails");
    expect(s.presetStoreFailures() == 1, "the failed store is counted in telemetry");
    expect(s.presetFilled(2) && playPreset(s, 2) == kept, "a failed store keeps the previous drum");
}

void clearFreesChunks() {
    Sampler s;
    recordDrum(s, 0, 1000);
    const uint32_t freeBefore = samplePool().freeChunks();
    expect(storePreset(s, 4, 0) == 1, "setup: slot 4 holds a copy");
    s.pushEvent(Sampler::EV_PRESET_CLEAR, 4, 0);
    std::vector<float> out(kFrames, 0.0f);
    s.renderInto(out.data(), kFrames);
    expect(!s.presetFilled(4), "a clear empties the slot");
    expect(samplePool().freeChunks() == freeBefore, "a clear returns the copy's chunks to the pool");
    expect(playPreset(s, 4) == 0, "a cleared slot plays nothing");
}

void silentTakeKeepsTheLoadedDrum() {
    constexpr int kKey = 3;
    constexpr int kNote = Sampler::BASE_NOTE + kKey;
    Sampler s;
    recordDrum(s, kKey, 1500);
    std::vector<float> untouched;
    s.pushEvent(Sampler::EV_NOTE_ON, kNote, 127);
    renderOut(s, untouched, kPlayBlocks);
    const uint32_t freeBefore = samplePool().freeChunks();

    std::vector<float> overTake;
    std::vector<int> silence(kFrames, 0);
    s.pushEvent(Sampler::EV_NOTE_ON, kNote, 127);
    renderOut(s, overTake, 40);
    s.pushEvent(Sampler::EV_REC_START, kKey, 0);
    for (int b = 0; b < 60; b++) {
        renderOut(s, overTake, 1);
        s.captureBlock(silence.data(), kFrames);
    }
    s.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    renderOut(s, overTake, kPlayBlocks - 100);
    expect(s.drumLoaded(kKey), "a silent take over a loaded drum leaves it loaded");
    expect(overTake == untouched, "a drum sounding through a silent take plays on sample for sample");
    expect(samplePool().freeChunks() == freeBefore, "the silent take's chunks all return to the pool");

    std::vector<float> again;
    s.pushEvent(Sampler::EV_NOTE_ON, kNote, 127);
    renderOut(s, again, kPlayBlocks);
    expect(again == untouched, "after a silent take the drum plays sample for sample as before");
}

void takeOverASoundingDrumFades() {
    constexpr int kKey = 4;
    constexpr int kNote = Sampler::BASE_NOTE + kKey;
    constexpr int kFadeFrames = 480;
    Sampler s;
    recordDrum(s, kKey, 1500);
    std::vector<float> out;
    std::vector<int> louder(kFrames, 3000);
    s.pushEvent(Sampler::EV_NOTE_ON, kNote, 127);
    renderOut(s, out, 40);
    s.pushEvent(Sampler::EV_REC_START, kKey, 0);
    for (int b = 0; b < 60; b++) {
        renderOut(s, out, 1);
        s.captureBlock(louder.data(), kFrames);
    }
    const size_t stopAt = out.size();
    s.pushEvent(Sampler::EV_REC_STOP, 0, 0);
    renderOut(s, out, 20);
    const double step = largestStepLsb(out, stopAt - 1, stopAt + 2 * kFadeFrames);
    std::printf("INFO a 1500 LSB drum replaced while sounding steps at most %.2f LSB (a cut steps 1500)\n", step);
    expect(step <= 1500.0 / kFadeFrames + 1.0 && out.back() == 0.0f, "a take with sound replaces a sounding drum with a 10 ms fade, not a cut");
    std::vector<float> fresh;
    s.pushEvent(Sampler::EV_NOTE_ON, kNote, 127);
    renderOut(s, fresh, 20);
    double peak = 0.0;
    for (const float v : fresh) peak = std::max(peak, 32768.0 * std::fabs((double)v));
    expect(peak > 2900.0 && peak < 3100.0, "the new take plays after the swap");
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
    failedStoreKeepsPreviousDrum();
    clearFreesChunks();
    storeOfEmptyDrumFails();
    silentTakeKeepsTheLoadedDrum();
    takeOverASoundingDrumFades();
    std::printf("%s: %d failure(s)\n", failures ? "FAILED" : "ALL PASSED", failures);
    return failures ? 1 : 0;
}
