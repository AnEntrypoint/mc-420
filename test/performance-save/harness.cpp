#include "control/apc_leds.h"
#include "storage/performance_files.h"
#include "storage/performance_store.h"

#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <memory>
#include <string>
#include <sys/wait.h>
#include <vector>

using namespace aloop;

namespace {

constexpr int kFrames = 64;
constexpr int kBeat = 24000;
constexpr int kPunchedLooper = LoopEngine::kLoopers - 1;
constexpr double kPi = 3.14159265358979323846;

int failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "PASS" : "FAIL", what);
    if (!ok) failures++;
}

struct Zones {
    std::map<std::string, float*> at;
    std::string box;
    void openVerticalBox(const char* label) { box = label; }
    void closeBox() {}
    void add(const char* label, float* zone) { at[box + "/" + label] = zone; }
    void addButton(const char* label, float* zone) { add(label, zone); }
    void addCheckButton(const char* label, float* zone) { add(label, zone); }
    void addHorizontalSlider(const char* label, float* zone, float, float, float, float) { add(label, zone); }
    void addHorizontalBargraph(const char* label, float* zone, float, float) { add(label, zone); }
    float& looper(int lp, const char* field) {
        char label[24];
        std::snprintf(label, sizeof label, "looper%2d/", lp);
        return *at.at(std::string(label) + field);
    }
};

struct Rig {
    std::unique_ptr<LoopEngine> loops = std::make_unique<LoopEngine>(&samplePool());
    std::unique_ptr<Sampler> sampler = std::make_unique<Sampler>();
    Zones zones;
    std::vector<float> in = std::vector<float>(kFrames), sum = in;
    std::vector<double> phase = std::vector<double>(kFrames);
    std::vector<float> samplerOut = std::vector<float>(kFrames);
    double masterPhase = 0.0;
    float masterLen = 0.0f;
    long clock = 0;
    long turns = 0;
    float punch = 1.0f;

    Rig() { loops->buildUserInterface(&zones); }

    float input(int looper) const { return 0.3f * (float)std::sin(2.0 * kPi * (110.0 + 13.0 * looper) * (double)clock / 48000.0); }

    void toTurn(long parity) {
        while (masterPhase != 0.0 || turns % 2 != parity) block(0);
    }

    void block(int looper, bool clearing = false) {
        for (int i = 0; i < kFrames; i++, clock++) {
            in[(size_t)i] = input(looper);
            phase[(size_t)i] = masterLen > 0.0f ? std::fmod(masterPhase + i, (double)masterLen) : 0.0;
        }
        masterPhase += kFrames;
        if (masterLen > 0.0f && masterPhase >= masterLen) {
            masterPhase = std::fmod(masterPhase, masterLen);
            turns++;
        }
        const LoopEngine::Inputs inputs{ in.data(), phase.data(), clearing ? 1.0f : 0.0f, punch, punch, masterLen, 0.0f, masterLen > 0.0f ? 4.0f : 16.0f, 0.0f };
        loops->compute(kFrames, inputs, sum.data(), nullptr);
        std::fill(samplerOut.begin(), samplerOut.end(), 0.0f);
        sampler->renderInto(samplerOut.data(), kFrames);
    }

    void stopPress(int lp, int length) {
        zones.looper(lp, "finishtarget") = (float)length;
        zones.looper(lp, "finishreq") = 1.0f;
        zones.looper(lp, "rec") = 0.0f;
        zones.looper(lp, "play") = 1.0f;
    }

    void record(int lp, int length, float punchAtStop = 1.0f) {
        zones.looper(lp, "rec") = 1.0f;
        for (int done = 0; done < length; done += kFrames) block(lp);
        if (masterLen == 0.0f) {
            masterLen = (float)length;
            masterPhase = 0.0;
        }
        punch = punchAtStop;
        stopPress(lp, length);
        for (int i = 0; i < 8; i++) block(lp);
        zones.looper(lp, "finishreq") = 0.0f;
        punch = 1.0f;
    }

    void recordSample(int target, double hz, int frames) {
        sampler->pushEvent(Sampler::EV_REC_START, target, 0);
        block(0);
        std::vector<int> tone(kFrames);
        for (int done = 0; done < frames; done += kFrames) {
            for (int i = 0; i < kFrames; i++) tone[(size_t)i] = (int)(9000.0 * std::sin(2.0 * kPi * hz * (done + i) / 48000.0));
            sampler->captureBlock(tone.data(), kFrames);
        }
        sampler->pushEvent(Sampler::EV_REC_STOP, 0, 0);
        block(0);
    }
};

struct Wav {
    int bits = 0;
    std::vector<uint8_t> data;
};

bool readWav(const std::string& path, Wav& out) {
    std::string bytes;
    if (!readTextFile(path, bytes, 64u << 20) || bytes.size() < 44 || bytes.compare(0, 4, "RIFF") != 0) return false;
    uint32_t size = 0;
    std::memcpy(&size, bytes.data() + 40, 4);
    out.bits = (uint8_t)bytes[34];
    out.data.assign(bytes.begin() + 44, bytes.end());
    return size == out.data.size();
}

SaveStatus waitForSave(const PerformanceStore& store) {
    while (store.status().running()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return store.status();
}

JsonValue manifestOf(const std::string& folder) {
    std::string text;
    JsonValue v;
    if (!readTextFile(folder + "/performance.json", text) || !JsonValue::parse(text, v)) v = JsonValue{};
    return v;
}

int unfinishedFolders(const std::string& mount) {
    int found = 0;
    if (DIR* d = opendir((mount + "/" + kPerformancesFolder).c_str())) {
        while (const dirent* e = readdir(d)) found += std::strncmp(e->d_name, ".saving-", 8) == 0;
        closedir(d);
    }
    return found;
}

NotePattern patternOf(int notes) {
    NotePattern p;
    resetPattern(p);
    p.noteCount = (uint16_t)notes;
    for (int i = 0; i < notes; i++) p.notes[i] = PatternNote{ (uint16_t)(i * 200), 120, (uint8_t)(48 + i % 25), 100 };
    return p;
}

bool samePattern(const NotePattern& a, const NotePattern& b) {
    std::vector<uint8_t> x(kMaxPatternBytes), y(kMaxPatternBytes);
    const size_t n = writePattern(a, x.data(), x.size());
    return n == writePattern(b, y.data(), y.size()) && std::equal(x.begin(), x.begin() + (long)n, y.begin());
}

PerformanceLoad waitForLoad(const PerformanceStore& store, PerformanceLoad leaving) {
    while (store.loadState() == leaving) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return store.loadState();
}

bool startLoaded(PerformanceStore& store, Rig& rig) {
    store.adopt(LooperParamSlots{});
    for (int blocks = 0; blocks < 100; blocks++) {
        const AdoptStep step = store.adoptBlock(*rig.loops, rig.sampler.get(), kFrames);
        if (step == AdoptStep::Fading) {
            rig.block(0, true);
            continue;
        }
        const PerformanceControls& c = store.loadedControls();
        rig.masterLen = (float)c.masterLen;
        rig.masterPhase = 0.0;
        rig.turns = 0;
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) rig.zones.looper(lp, "play") = c.playing >> lp & 1u ? 1.0f : 0.0f;
        store.releaseAdopted();
        return step == AdoptStep::Adopted;
    }
    return false;
}

float worstLoopDifference(Rig& a, Rig& b, int frames) {
    float worst = 0.0f;
    for (int done = 0; done < frames; done += kFrames) {
        a.block(0);
        b.block(0);
        for (int i = 0; done >= 256 && i < kFrames; i++) worst = std::max(worst, std::fabs(a.sum[(size_t)i] - b.sum[(size_t)i]));
    }
    return worst;
}

bool samplersSoundAlike(Rig& a, Rig& b) {
    bool sounded = false;
    for (int state = -1; state < kPerformanceButtons; state++) {
        for (int block = 0; block < 200; block++) {
            for (Rig* rig : { &a, &b }) {
                if (block == 0 && state >= 0) rig->sampler->pushEvent(Sampler::EV_STATE_APPLY, state, 0);
                if (block == 1) for (int k = 0; k < 6; k++) rig->sampler->pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE + k, 90 + k);
                if (block == 1) rig->sampler->pushEvent(Sampler::EV_NOTE_ON, 84, 100);
                if (block == 100) rig->sampler->pushEvent(Sampler::EV_NOTE_OFF, 84, 0);
                rig->block(0);
            }
            if (a.samplerOut != b.samplerOut) return false;
            for (const float v : a.samplerOut) sounded = sounded || v != 0.0f;
        }
    }
    return sounded;
}

PerformanceControls controlsOf(const Rig& rig) {
    PerformanceControls c;
    c.bpm = 120.0;
    c.beats = 4.0;
    c.masterLen = (long)rig.masterLen;
    c.playing = (1u << LoopEngine::kLoopers) - 1;
    for (float& v : c.volume) v = 0.75f;
    c.sound.envelopes = rig.sampler->envelopes();
    for (int b = 0; b < kPerformanceButtons; b++) {
        c.button[b].hasState = true;
        c.button[b].sound.dials[1] = 0.1f * (float)b;
    }
    c.patterns.resize(kPerformanceButtons + 1);
    for (NotePattern& p : c.patterns) resetPattern(p);
    c.patterns[2] = patternOf(5);
    c.patterns[PerformanceControls::kCurrentPattern] = patternOf(40);
    c.button[3].hasArrangement = true;
    c.button[3].arrangement = 0x00F0Fu;
    return c;
}

bool loopFileMatchesEngine(Rig& rig, const std::string& folder, int looper) {
    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) rig.zones.looper(lp, "play") = lp == looper ? 1.0f : 0.0f;
    for (int i = 0; i < 16; i++) rig.block(0);
    Wav wav;
    char name[32];
    std::snprintf(name, sizeof name, "/loops/looper%02d.wav", looper);
    if (!readWav(folder + name, wav) || wav.bits != 32) return false;
    const int frames = (int)(wav.data.size() / 4);
    std::vector<float> saved((size_t)frames);
    std::memcpy(saved.data(), wav.data.data(), wav.data.size());
    const JsonValue manifest = manifestOf(folder);
    long differing = 0;
    for (int done = 0; done < frames; done += kFrames) {
        rig.block(0);
        const int first = (int)rig.zones.looper(looper, "readposdiag2") - (kFrames - 1);
        for (int i = 0; i < kFrames; i++) differing += saved[(size_t)((first + i + frames) % frames)] != rig.sum[(size_t)i];
    }
    if (differing) std::printf("looper %d: %ld of %d samples differ\n", looper, differing, frames);
    return differing == 0;
}

void logRecLight(const std::vector<std::pair<unsigned, uint8_t>>& changes) {
    std::printf("REC light over time (ms:value):");
    for (const auto& [ms, value] : changes) std::printf(" %u:%u", ms, value);
    std::printf("\n");
}

}

int main(int argc, char** argv) {
    const std::string mount = argc > 1 ? argv[1] : "/dev/shm";
    samplePoolConfigure(256u << 20);
    removeTree(mount + "/" + kPerformancesFolder);

    Rig rig;
    PerformanceStore store(mount, 48000);
    {
        PerformanceStore unmounted("/usr/bin", 48000);
        expect(!unmounted.save(PerformanceControls{}) && unmounted.state() == PerformanceSave::Failed, "a save without a drive fails at once");
    }
    expect(store.save(PerformanceControls{}), "a save with nothing recorded starts");
    while (store.state() == PerformanceSave::Capturing) store.captureBlock(*rig.loops, rig.sampler.get(), 0.0);
    expect(waitForSave(store).state == PerformanceSave::Failed && listPerformances(mount).empty(), "and fails, leaving nothing on the drive");

    for (int lp = 0; lp < LoopEngine::kLoopers; lp++) rig.record(lp, lp % 3 == 1 ? 2 * 4 * kBeat : 4 * kBeat, lp == kPunchedLooper ? 2.0f : 1.0f);
    for (int b = 0; b < kPerformanceButtons; b++) {
        rig.recordSample(-1, 220.0 + 20.0 * b, 48000);
        for (int k = 0; k < 6; k++) rig.recordSample(k, 90.0 + 30.0 * k + b, 9600);
        rig.sampler->pushEvent(Sampler::EV_STATE_STORE, b, 0);
        rig.block(0);
    }
    const uint32_t freeBefore = samplePool().freeChunks();

    ApcGrid grid;
    ApcLeds leds;
    std::vector<std::pair<unsigned, uint8_t>> recLight;
    unsigned lightClock = 1;
    auto drawLights = [&](const SaveStatus& status) {
        leds.refresh(lightClock, grid, false, [&](int note, uint8_t value) {
            if (note == kApcBtnRec) recLight.emplace_back(lightClock, value);
            return true;
        }, nullptr, BeatPadClock{}, status);
    };
    for (; lightClock < 2100; lightClock += 33) drawLights(store.status());

    store.save(controlsOf(rig));
    const long parityAtSave = rig.turns % 2;
    int blocks = 0;
    double longestUs = 0.0;
    while (store.state() == PerformanceSave::Capturing) {
        rig.block(0);
        const auto t0 = std::chrono::steady_clock::now();
        store.captureBlock(*rig.loops, rig.sampler.get(), (double)rig.phase[kFrames - 1]);
        longestUs = std::max(longestUs, std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count());
        blocks++;
    }
    std::printf("snapshot taken in %d blocks, longest %.1f us of audio-thread time\n", blocks, longestUs);
    const auto began = std::chrono::steady_clock::now();
    const unsigned lightBegan = lightClock;
    int lastPermille = 0;
    bool rising = true;
    for (;;) {
        const SaveStatus status = store.status();
        rising = rising && status.permille >= lastPermille;
        lastPermille = status.permille;
        lightClock = lightBegan + (unsigned)std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - began).count();
        drawLights(status);
        if (!status.running()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(33));
    }
    const unsigned savedAt = lightClock;
    for (; lightClock < savedAt + 3500; lightClock += 33) drawLights(store.status());
    logRecLight(recLight);
    expect(store.state() == PerformanceSave::Done, "20 loops and 10 sampler states are saved");
    expect(rising && lastPermille == 1000, "progress only rises and ends at 1000 permille");
    expect(recLight.size() > 3 && recLight.back().second == kLedOff, "the REC light blinks while saving and goes dark afterwards");
    expect(samplePool().freeChunks() == freeBefore, "the save gives back every chunk it held");

    std::vector<SavedPerformance> saved = listPerformances(mount);
    expect(saved.size() == 1 && saved[0].button == 0, "the first performance takes button 0");
    const std::string first = saved.empty() ? "" : saved[0].folder;
    const JsonValue manifest = manifestOf(first);
    expect(manifest["loops"].items.size() == LoopEngine::kLoopers && manifest["buttons"].items.size() == kPerformanceButtons, "the manifest lists every loop and button");
    expect(manifest["buttons"].items.size() > 3 && (uint32_t)manifest["buttons"].items[3]["arrangement"].number() == 0x00F0Fu, "a pause arrangement is in the manifest");
    bool loopsSame = true;
    for (int lp = 0; lp < kPunchedLooper; lp++) loopsSame = loopFileMatchesEngine(rig, first, lp) && loopsSame;
    expect(loopsSame, "every loop file holds what the looper plays, sample for sample");

    bool clipsSame = true;
    for (int b = 0; b < kPerformanceButtons; b++) {
        Sampler::Bank bank;
        bank.reserve(&samplePool());
        rig.sampler->shareStateBank(b, bank);
        char folder[32];
        std::snprintf(folder, sizeof folder, "/sampler/slot-%02d/", b);
        for (int k = -1; k < 6; k++) {
            const Sampler::Clip& clip = k < 0 ? bank.chrom : bank.drum[k];
            char name[24];
            if (k < 0) std::snprintf(name, sizeof name, "keys.wav");
            else std::snprintf(name, sizeof name, "drum-%02d.wav", k);
            Wav wav;
            clipsSame = clipsSame && readWav(first + folder + name, wav) && wav.bits == 16 && (int)wav.data.size() == 2 * clip.len;
            for (int i = 0; clipsSame && i < clip.len; i++) {
                int16_t v = 0;
                std::memcpy(&v, &wav.data[(size_t)i * 2], 2);
                clipsSame = (float)v == clip.track.read(clip.origin + i);
            }
        }
    }
    expect(clipsSame, "every sampler state's keys and drums are saved bit for bit");

    {
        PerformanceStore restarted(mount, 48000);
        restarted.refreshList();
        while (restarted.savedButtons() == 0) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        expect(restarted.savedButtons() == 1u, "after a restart the saved performance is offered on its button");
        Rig loaded;
        loaded.record(5, 4 * kBeat);
        loaded.recordSample(0, 500.0, 9600);
        expect(restarted.load(0) && !restarted.load(0), "a load starts, and a second one is refused meanwhile");
        expect(waitForLoad(restarted, PerformanceLoad::Reading) == PerformanceLoad::Ready, "every file is read back");
        expect(samePattern(restarted.loadedControls().patterns[2], patternOf(5))
               && samePattern(restarted.loadedControls().patterns[PerformanceControls::kCurrentPattern], patternOf(40))
               && restarted.loadedControls().patterns[1].empty(), "the patterns come back, and a state without one has none");
        expect(restarted.loadedControls().button[3].arrangement == 0x00F0Fu && restarted.loadedControls().button[4].sound.dials[1] == 0.4f
               && restarted.loadedControls().volume[7] == 0.75f, "arrangements, dials and volumes come back");
        expect(startLoaded(restarted, loaded), "the running performance fades and the loaded one takes over");
        for (int lp = 0; lp < LoopEngine::kLoopers; lp++) rig.zones.looper(lp, "play") = 1.0f;
        for (int i = 0; i < 16; i++) rig.block(0);
        rig.toTurn(parityAtSave);
        const float punched = worstLoopDifference(rig, loaded, 2 * 4 * kBeat);
        std::printf("all 20 loops, two turns: worst difference %g\n", (double)punched);
        expect(punched < 1e-4f, "with a loop at double speed the loaded mix is the saved mix");
        rig.zones.looper(kPunchedLooper, "play") = loaded.zones.looper(kPunchedLooper, "play") = 0.0f;
        for (int i = 0; i < 16; i++) { rig.block(0); loaded.block(0); }
        expect(worstLoopDifference(rig, loaded, 2 * 4 * kBeat) == 0.0f, "the other 19 loops play sample for sample as before the restart");
        expect(samplersSoundAlike(rig, loaded), "the live sampler and all ten states sound sample for sample as before the restart");

        waitForLoad(restarted, PerformanceLoad::Adopted);
        const std::string damaged = first + "/loops/looper04.wav";
        expect(truncate(damaged.c_str(), 1000) == 0 && restarted.load(0) && waitForLoad(restarted, PerformanceLoad::Reading) == PerformanceLoad::Failed,
               "a performance with a damaged file is refused and nothing playing changes");
        restarted.acknowledgeFailedLoad();
    }
    expect(samplePool().freeChunks() == freeBefore, "loading and leaving a performance loses no chunk");

    {
        const std::string kitRoot = "assets/factory-kits";
        PerformanceStore atBoot(mount, 48000, { "/nowhere/*/factory-kits", kitRoot });
        Rig rig2;
        while (atBoot.kitsReady() != (1u << kFactoryKits) - 1u && rig2.clock < 48000L * 120) {
            rig2.block(0);
            atBoot.captureBlock(*rig2.loops, rig2.sampler.get(), rig2.masterPhase);
            if (rig2.clock > 48000L) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        expect(atBoot.kitsReady() == (1u << kFactoryKits) - 1u, "all five factory kits are read once the audio has run for a second");
        std::printf("the five kits hold %.1f MB of the sample pool\n", (double)(freeBefore - samplePool().freeChunks()) * SamplePool::kChunkSamples * 4.0 / 1e6);
        for (int k = 0; k < kFactoryKits; k++) {
            const int button = 2 * (4 - k) + 1;
            rig2.sampler->offerState(button, atBoot.kit(k).bank);
            rig2.sampler->setEnvelopes(atBoot.kit(k).sound.envelopes);
            rig2.sampler->pushEvent(Sampler::EV_STATE_APPLY, button, 0);
            for (int i = 0; i < 40; i++) rig2.block(0);
            int silent = 0, loudest = 0;
            auto play = [&](std::vector<int> notes, int blocks) {
                int peak = 0;
                for (const int n : notes) rig2.sampler->pushEvent(Sampler::EV_NOTE_ON, n, 127);
                for (int i = 0; i < blocks; i++) {
                    rig2.block(0);
                    for (const float v : rig2.samplerOut) peak = std::max(peak, (int)std::lround(32768.0f * std::fabs(v)));
                }
                for (const int n : notes) rig2.sampler->pushEvent(Sampler::EV_NOTE_OFF, n, 0);
                return peak;
            };
            for (int key = 0; key < Sampler::NUM_DRUM; key++) silent += play({ Sampler::BASE_NOTE + key }, 100) < 300;
            silent += play({ 84 }, 200) < 300;
            for (int i = 0; i < 2000; i++) rig2.block(0);
            for (const int kick : { 48, 59 }) for (const int snare : { 50, 51, 62, 64 }) for (const int bass : { 70, 71 }) {
                loudest = std::max(loudest, play({ kick, snare, bass }, 400));
                for (int i = 0; i < 1600; i++) rig2.block(0);
            }
            std::printf("%s: kick, snare and bass at full velocity peak at %.2f dBFS\n", kFactoryKitNames[k], 20.0 * std::log10(loudest / 32768.0));
            expect(silent == 0, "all 25 drums and the keys sound");
            expect(loudest > 8000 && loudest <= 32767, "kick, snare and bass at full velocity stay under full scale");
        }
    }
    expect(samplePool().freeChunks() == freeBefore, "the kits' chunks all come back");
    {
        const std::string tone = mount + "/tone.wav";
        double worstError = 0.0, leak = 0.0;
        for (const double hz : { 60.0, 1000.0, 10000.0, 18000.0, 23500.0 }) {
            Sampler::Clip clip;
            clip.track.reserve(&samplePool(), Sampler::DRUM_MAX);
            {
                WavWriter out(tone, 48000, false, 48000, nullptr);
                for (int i = 0; i < 48000; i++) out.put((float)(16000.0 * std::sin(2.0 * M_PI * hz * i / 48000.0)));
                out.finish();
            }
            expect(readClip(tone, 44100, 1.0f, clip) && clip.len == 44100, "a 48 kHz clip loads at 44.1 kHz with its length in seconds kept");
            for (int i = 200; i < 43900; i++) {
                const double ideal = hz < 22050.0 ? 16000.0 * std::sin(2.0 * M_PI * hz * i / 44100.0) : 0.0;
                double& worst = hz < 22050.0 ? worstError : leak;
                worst = std::max(worst, std::fabs(clip.track.read(i) - ideal));
            }
        }
        unlink(tone.c_str());
        std::printf("48 to 44.1 kHz: worst error %.1f dB below the tone up to 18 kHz, folded 23.5 kHz %.1f dB below\n",
                    20.0 * std::log10(16000.0 / worstError), 20.0 * std::log10(16000.0 / leak));
        expect(worstError < 16.0 && leak < 16.0, "the converted tone is right and nothing folds back");
        const auto before = std::chrono::steady_clock::now();
        for (int k = 0; k < kFactoryKits; k++) {
            FactoryKit kit;
            kit.bank.reserve(&samplePool());
            expect(readKit(std::string("assets/factory-kits/") + kFactoryKitNames[k], 44100, kit.bank, kit.sound), "a factory kit loads at 44.1 kHz");
        }
        std::printf("all five kits converted in %.0f ms\n", std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count());
    }
    expect(samplePool().freeChunks() == freeBefore, "the converted clips' chunks all come back");

    const pid_t victim = fork();
    if (victim == 0) {
        PerformanceStore dying(mount, 48000);
        dying.save(controlsOf(rig));
        while (dying.state() == PerformanceSave::Capturing) dying.captureBlock(*rig.loops, rig.sampler.get(), 0.0);
        while (dying.status().permille < 500 && dying.status().running()) std::this_thread::sleep_for(std::chrono::microseconds(200));
        kill(getpid(), SIGKILL);
    }
    int how = 0;
    waitpid(victim, &how, 0);
    expect(WIFSIGNALED(how) && unfinishedFolders(mount) == 1, "a save killed halfway leaves an unfinished folder");
    saved = listPerformances(mount);
    expect(saved.size() == 1 && saved[0].folder == first && manifestOf(first).isObject(), "the earlier performance is still there and the unfinished one is not offered");

    store.save(controlsOf(rig));
    while (store.state() == PerformanceSave::Capturing) { rig.block(0); store.captureBlock(*rig.loops, rig.sampler.get(), (double)rig.phase[kFrames - 1]); }
    expect(waitForSave(store).state == PerformanceSave::Done && unfinishedFolders(mount) == 0, "the next save removes the unfinished folder");
    saved = listPerformances(mount);
    expect(saved.size() == 2 && saved[0].button == 1 && saved[1].folder == first, "the second performance takes button 1");

    expect(store.remove(0), "the first performance is deleted");
    while (store.savedButtons() & 1u) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    saved = listPerformances(mount);
    std::string gone;
    expect(saved.size() == 1 && saved[0].button == 1 && access(first.c_str(), F_OK) != 0 && unfinishedFolders(mount) == 0, "only that folder is gone");

    std::vector<SavedPerformance> full;
    for (int i = 0; i < 12; i++) full.insert(full.begin(), SavedPerformance{ "", i + 1, buttonForNewPerformance(full) });
    expect(full[0].button == 1 && full[1].button == 0 && full[2].button == 9, "with every button taken, a new performance replaces the oldest one shown");

    if (argc <= 2) removeTree(mount + "/" + kPerformancesFolder);
    std::printf("%s\n", failures ? "performance-save: FAIL" : "performance-save: PASS");
    return failures ? 1 : 0;
}
