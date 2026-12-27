#include "control/apc_leds.h"
#include "../support/grid_at_rest.h"
#include "storage/performance_files.h"
#include "storage/performance_store.h"
#include "storage/sha256.h"

#include <chrono>
#include <cmath>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <sys/stat.h>
#include <sys/wait.h>
#include <vector>

using namespace aloop;

namespace {

constexpr int kFrames = 64;
constexpr int kBeat = 24000;
constexpr int kPunchedLooper = LoopEngine::kLoopers - 1;
constexpr int kDrumOnlyButton = 7;
constexpr int kStoredDrumKey = 2;
constexpr int kRecordedStates = kPerformanceButtons - 1;
constexpr int kClipsPerState = 7;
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

int foldersStartingWith(const std::string& folder, const char* prefix) {
    int found = 0;
    if (DIR* d = opendir(folder.c_str())) {
        while (const dirent* e = readdir(d)) found += std::strncmp(e->d_name, prefix, std::strlen(prefix)) == 0;
        closedir(d);
    }
    return found;
}

int unfinishedFolders(const std::string& mount) { return foldersStartingWith(mount + "/" + kPerformancesFolder, ".saving-"); }

int removedFolders(const std::string& mount) { return foldersStartingWith(mount + "/" + kPerformancesFolder, kRemovedPrefix); }

int filesIn(const std::string& folder) {
    int found = 0;
    if (DIR* d = opendir(folder.c_str())) {
        while (const dirent* e = readdir(d)) found += e->d_name[0] != '.';
        closedir(d);
    }
    return found;
}

JsonValue jsonFile(const std::string& path) {
    std::string text;
    JsonValue v;
    if (!readTextFile(path, text) || !JsonValue::parse(text, v)) v = JsonValue{};
    return v;
}

bool writeWhole(const std::string& path, const std::string& bytes) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    const bool ok = std::fwrite(bytes.data(), 1, bytes.size(), f) == bytes.size();
    return std::fclose(f) == 0 && ok;
}

bool copyFile(const std::string& from, const std::string& to) {
    std::string bytes;
    return readTextFile(from, bytes, 64u << 20) && writeWhole(to, bytes);
}

std::string jsonText(const JsonValue& v) {
    switch (v.kind) {
        case JsonValue::Kind::Null: return "null";
        case JsonValue::Kind::Bool: return v.truth ? "true" : "false";
        case JsonValue::Kind::Number: return jsonNumber(v.num);
        case JsonValue::Kind::String: return "\"" + v.str + "\"";
        case JsonValue::Kind::Array: {
            std::string out = "[";
            for (size_t i = 0; i < v.items.size(); i++) out += (i ? ", " : "") + jsonText(v.items[i]);
            return out + "]";
        }
        case JsonValue::Kind::Object: {
            std::string out = "{";
            bool first = true;
            for (const auto& [key, value] : v.fields) {
                out += (first ? "\"" : ", \"") + key + "\": " + jsonText(value);
                first = false;
            }
            return out + "}";
        }
    }
    return "null";
}

JsonValue textValue(const std::string& s) {
    JsonValue v;
    v.kind = JsonValue::Kind::String;
    v.str = s;
    return v;
}

bool rewriteAsFormat1(const std::string& from, const std::string& to, int button) {
    if (std::system(("rm -rf '" + to + "' && cp -r '" + from + "' '" + to + "'").c_str()) != 0) return false;
    const std::string clips = to + "/" + kClipsFolder;
    auto rewriteKit = [&](const std::string& kitFolder) {
        JsonValue kit = jsonFile(kitFolder + "/kit.json");
        if (!kit.isObject() || kit.fields.count("factory")) return false;
        auto toFile = [&](JsonValue& entry, const std::string& name) {
            const std::string clip = entry["clip"].str;
            entry.fields.erase("clip");
            entry.fields["file"] = textValue(name);
            return copyFile(clips + "/" + clip, kitFolder + "/" + name);
        };
        if (kit.fields.count("keys") && !toFile(kit.fields["keys"], "keys.wav")) return false;
        for (auto& [slot, entry] : kit.fields["slots"].fields) {
            char name[24];
            std::snprintf(name, sizeof name, "drum-%02d.wav", std::atoi(slot.c_str()));
            if (!toFile(entry, name)) return false;
        }
        return writeWhole(kitFolder + "/kit.json", jsonText(kit));
    };
    JsonValue manifest = jsonFile(to + "/performance.json");
    manifest.fields["format"].num = 1;
    manifest.fields["button"].num = button;
    manifest.fields["order"].num = 0;
    bool ok = rewriteKit(to + "/sampler/current");
    for (JsonValue& entry : manifest.fields["buttons"].items) {
        char slot[48];
        std::snprintf(slot, sizeof slot, "/sampler/slot-%02d", (int)entry["button"].number());
        if (entry["state"].boolean()) ok = ok && rewriteKit(to + slot);
        if (!entry.fields.count("drum_clip")) continue;
        mkdir((to + slot).c_str(), 0755);
        ok = ok && copyFile(clips + "/" + entry["drum_clip"].str, to + slot + "/drum.wav");
        entry.fields.erase("drum_clip");
    }
    return ok && removeTree(clips) && writeWhole(to + "/performance.json", jsonText(manifest));
}

bool sha256KnownAnswers() {
    const std::pair<std::string, const char*> cases[] = {
        { "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
        { "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
        { "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
        { std::string(1000000, 'a'), "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0" } };
    for (const auto& [text, digest] : cases) {
        Sha256 h;
        h.add(text.data(), text.size());
        if (h.hex() != digest) return false;
    }
    return true;
}

bool sameChunks(const Sampler::Clip& a, const Sampler::Clip& b) {
    return a.loaded && b.loaded && a.origin == b.origin && a.len == b.len
        && a.track.chunkAt(a.origin >> ClipTrack::kChunkShift) == b.track.chunkAt(b.origin >> ClipTrack::kChunkShift);
}

template <typename Done>
bool waitFor(Done done) {
    for (int i = 0; i < 5000 && !done(); i++) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    return done();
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

bool adoptsOnPhraseTop(PerformanceStore& store, Rig& rig, double phaseShift) {
    store.adopt(LooperParamSlots{});
    int faded = 0, waited = 0;
    bool silentBeforeTop = false;
    for (int blocks = 0; blocks < 20000; blocks++) {
        const PhrasePosition phrase{ rig.masterPhase + phaseShift, (double)rig.masterLen, 1.0 };
        const AdoptStep step = store.adoptBlock(*rig.loops, rig.sampler.get(), kFrames, phrase);
        if (step == AdoptStep::None) {
            if (faded) return false;
            waited++;
            rig.block(0);
            continue;
        }
        if (step == AdoptStep::Fading) {
            faded += kFrames;
            rig.block(0, true);
            silentBeforeTop = rig.loops->silent();
            continue;
        }
        const double top = std::fmod(phrase.phase + store.adoptedAtFrame(), phrase.length);
        store.releaseAdopted();
        std::printf("phrase-timed adoption: waited %d blocks, faded %d frames, top %d frames into the adopting block, phase there %g\n",
                    waited, faded, store.adoptedAtFrame(), top);
        return top == 0.0 && silentBeforeTop && faded >= 960 && faded < 960 + kFrames;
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
    c.balance.allLoops = 0.0f;
    for (int lp = 0; lp < LoopBalance::kLoops; lp++) c.balance.ride[(size_t)lp] = lp % 2 ? LoopRide::louderThanTheRest(0.6f, 0.1f) : LoopRide::inBalance(1.0f / (float)(lp + 3));
    c.moves.lanes = { StoredLane{ 2, "gate", 0.3f, 1.0f, { 0.1f, 0.1f, 0.1f, 0.7f, 1.0f / 3.0f } }, StoredLane{ 19, "level", 0.25f, 0.5f, {} }, StoredLane{ 2, "CUTOFF", 0.5f, 1.0f, { 0.5f, 0.6f } } };
    c.moves.synthSound = "DUB BASS";
    c.moves.synthDials = { { "CUTOFF", 0.5f }, { "RESONANCE", 1.0f / 3.0f } };
    c.sound.envelopes = rig.sampler->envelopes();
    for (int b = 0; b < kPerformanceButtons; b++) {
        c.button[b].hasState = b != kDrumOnlyButton;
        c.button[b].sound.dials[1] = 0.1f * (float)b;
    }
    c.button[kDrumOnlyButton].drumKey = kStoredDrumKey;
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
    const bool oneSave = argc > 2 && std::string(argv[2]) == "one-save";
    samplePoolConfigure(256u << 20);
    removeTree(mount + "/" + kPerformancesFolder);
    expect(sha256KnownAnswers(), "SHA-256 gives the published digests");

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
    rig.sampler->pushEvent(Sampler::EV_STATE_CLEAR, kDrumOnlyButton, 0);
    rig.sampler->pushEvent(Sampler::EV_PRESET_STORE, kDrumOnlyButton, kStoredDrumKey);
    rig.block(0);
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
    expect(store.state() == PerformanceSave::Done, "20 loops, nine sampler states and a stored drum are saved");
    expect(rising && lastPermille == 1000, "progress only rises and ends at 1000 permille");
    constexpr unsigned kLightFrameMs = 33;
    const bool saveOutlastedLightFrames = savedAt - lightBegan > 4 * kLightFrameMs;
    std::printf("the save took %u ms of light clock\n", savedAt - lightBegan);
    expect(recLight.size() > (saveOutlastedLightFrames ? 3u : 1u) && recLight.back().second == kLedOff,
           "the REC light blinks while a save lasts, shows the outcome and goes dark afterwards");
    expect(samplePool().freeChunks() == freeBefore, "the save gives back every chunk it held");
    if (oneSave) return failures ? 1 : 0;

    std::vector<SavedPerformance> saved = listPerformances(mount);
    expect(saved.size() == 1 && saved[0].button == 0, "the first performance takes button 0");
    const std::string first = saved.empty() ? "" : saved[0].folder;
    const JsonValue manifest = manifestOf(first);
    expect(manifest["loops"].items.size() == LoopEngine::kLoopers && manifest["buttons"].items.size() == kPerformanceButtons, "the manifest lists every loop and button");
    expect(manifest["buttons"].items.size() > 3 && (uint32_t)manifest["buttons"].items[3]["arrangement"].number() == 0x00F0Fu, "a pause arrangement is in the manifest");
    bool loopsSame = true;
    for (int lp = 0; lp < kPunchedLooper; lp++) loopsSame = loopFileMatchesEngine(rig, first, lp) && loopsSame;
    expect(loopsSame, "every loop file holds what the looper plays, sample for sample");

    expect((int)manifest["format"].number() == kManifestFormat, "the manifest says which format it is");
    const std::string clipFolder = first + "/" + kClipsFolder + "/";
    auto clipFileHolds = [&](const std::string& name, const Sampler::Clip& clip) {
        Wav wav;
        bool same = !name.empty() && readWav(clipFolder + name, wav) && wav.bits == 16 && (int)wav.data.size() == 2 * clip.len;
        for (int i = 0; same && i < clip.len; i++) {
            int16_t v = 0;
            std::memcpy(&v, &wav.data[(size_t)i * 2], 2);
            same = (float)v == clip.track.read(clip.origin + i);
        }
        return same;
    };
    bool clipsSame = true;
    for (int b = 0; b < kPerformanceButtons; b++) {
        if (b == kDrumOnlyButton) continue;
        Sampler::Bank bank;
        bank.reserve(&samplePool());
        rig.sampler->shareStateBank(b, bank);
        char kitFile[48];
        std::snprintf(kitFile, sizeof kitFile, "/sampler/slot-%02d/kit.json", b);
        const JsonValue kit = jsonFile(first + kitFile);
        clipsSame = clipsSame && clipFileHolds(kit["keys"]["clip"].str, bank.chrom);
        for (int k = 0; k < 6; k++) clipsSame = clipsSame && clipFileHolds(kit["slots"][std::to_string(k).c_str()]["clip"].str, bank.drum[k]);
    }
    expect(clipsSame, "every sampler state's keys and drums are saved bit for bit");
    const JsonValue currentKit = jsonFile(first + "/sampler/current/kit.json");
    char lastSlot[48];
    std::snprintf(lastSlot, sizeof lastSlot, "/sampler/slot-%02d/kit.json", kPerformanceButtons - 1);
    const JsonValue lastStateKit = jsonFile(first + lastSlot);
    std::string drumOnlyClip;
    for (const JsonValue& entry : manifest["buttons"].items)
        if ((int)entry["button"].number() == kDrumOnlyButton) drumOnlyClip = entry["drum_clip"].str;
    std::printf("%d clip files for %d sampler states, the live bank and a stored drum\n", filesIn(clipFolder), kRecordedStates);
    expect(filesIn(clipFolder) == kRecordedStates * kClipsPerState, "each distinct clip is written once");
    expect(jsonText(currentKit["keys"]) == jsonText(lastStateKit["keys"]) && jsonText(currentKit["slots"]) == jsonText(lastStateKit["slots"]),
           "the live bank names the files of the state it equals");
    expect(!drumOnlyClip.empty() && drumOnlyClip == currentKit["slots"][std::to_string(kStoredDrumKey).c_str()]["clip"].str,
           "a stored drum names the file of the drum it was stored from");

    {
        PerformanceStore restarted(mount, 48000);
        restarted.refreshList();
        if (!waitFor([&] { return restarted.savedButtons() != 0; })) {
            std::printf("FAIL no saved performance is found on %s: the first save failed, see above\n", mount.c_str());
            std::fflush(stdout);
            std::_Exit(1);
        }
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
        expect(restarted.loadedControls().moves == controlsOf(rig).moves, "the loops' moves, flat settings and the synth's sound under its moves come back to the last bit");
        const LoopBalance wanted = controlsOf(rig).balance, &got = restarted.loadedControls().balance;
        bool sameBalance = got.allLoops == wanted.allLoops;
        for (size_t lp = 0; lp < got.ride.size(); lp++)
            sameBalance = sameBalance && got.ride[lp].at == wanted.ride[lp].at && got.ride[lp].volume == wanted.ride[lp].volume && got.ride[lp].top == wanted.ride[lp].top && got.ride[lp].joined == wanted.ride[lp].joined;
        expect(sameBalance, "the balance of loops faded to silence comes back exactly");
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
        {
            Sampler::Bank live;
            live.reserve(&samplePool());
            loaded.sampler->shareLiveBank(live);
            Sampler::Clip stored;
            stored.track.reserve(&samplePool(), Sampler::DRUM_MAX);
            loaded.sampler->shareStoredDrum(kDrumOnlyButton, stored);
            expect(restarted.loadedControls().button[kDrumOnlyButton].drumKey == kStoredDrumKey && sameChunks(stored, live.drum[kStoredDrumKey]),
                   "a clip saved once loads once, and the stored drum shares the live drum's audio");
        }

        waitForLoad(restarted, PerformanceLoad::Adopted);
        const std::string formatOne = mount + "/" + kPerformancesFolder + "/format-one";
        expect(rewriteAsFormat1(first, formatOne, 2), "a format 1 copy of the performance is laid out");
        restarted.refreshList();
        waitFor([&] { return (restarted.savedButtons() & 4u) != 0; });
        Rig older, newer;
        expect(restarted.load(2) && waitForLoad(restarted, PerformanceLoad::Reading) == PerformanceLoad::Ready && startLoaded(restarted, older),
               "a format 1 performance still loads");
        waitForLoad(restarted, PerformanceLoad::Adopted);
        expect(restarted.load(0) && waitForLoad(restarted, PerformanceLoad::Reading) == PerformanceLoad::Ready && startLoaded(restarted, newer),
               "the format 2 original loads beside it");
        waitForLoad(restarted, PerformanceLoad::Adopted);
        expect(samplersSoundAlike(newer, older), "and both sound sample for sample alike");
        removeTree(formatOne);
        restarted.refreshList();
        waitFor([&] { return restarted.savedButtons() == 1u; });

        for (const double shift : { 0.0, 17.0 }) {
            expect(restarted.load(0) && waitForLoad(restarted, PerformanceLoad::Reading) == PerformanceLoad::Ready && adoptsOnPhraseTop(restarted, loaded, shift),
                   "a load given the phrase fades from 960 frames before the top and lands on it");
            waitForLoad(restarted, PerformanceLoad::Adopted);
        }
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
        bool noneShown = true;
        for (int number = kFirstKitNumber; kitOfNumber(number).there(); number++)
            noneShown = noneShown && !soundShelf().hasKit(kitOfNumber(number)) && !atBoot.shelfKit(kitOfNumber(number));
        expect(noneShown, "a factory kit never stands on a coded kit's shelf place");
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

        PerformanceControls kits;
        kits.patterns.resize(kPerformanceButtons + 1);
        for (NotePattern& p : kits.patterns) resetPattern(p);
        for (int k = 0; k < kFactoryKits; k++) kits.button[2 * (4 - k) + 1].hasState = true;
        auto saveKits = [&] {
            if (!atBoot.save(kits)) return false;
            while (atBoot.state() == PerformanceSave::Capturing) { rig2.block(0); atBoot.captureBlock(*rig2.loops, rig2.sampler.get(), 0.0, kFrames); }
            return waitForSave(atBoot).state == PerformanceSave::Done;
        };
        const std::string copies = mount + "/" + kPerformancesFolder + "/" + kFactoryCopiesFolder;
        expect(saveKits(), "a performance holding the five factory kits is saved");
        std::vector<SavedPerformance> withKits = listPerformances(mount);
        const std::string kitPerformance = withKits.empty() ? "" : withKits.front().folder;
        bool referenced = true;
        std::vector<std::string> digests;
        for (int k = 0; k < kFactoryKits; k++) {
            char slot[48];
            std::snprintf(slot, sizeof slot, "/sampler/slot-%02d/kit.json", 2 * (4 - k) + 1);
            const JsonValue kit = jsonFile(kitPerformance + slot);
            const std::string digest = kit["sha256"].str;
            referenced = referenced && kit["factory"].str == kFactoryKitNames[k] && digest.size() == 64 && !kit["keys"].isObject();
            digests.push_back(digest);
            referenced = referenced && access((copies + "/" + kFactoryKitNames[k] + "-" + digest.substr(0, 16) + "/kit.json").c_str(), F_OK) == 0;
        }
        const JsonValue liveKit = jsonFile(kitPerformance + "/sampler/current/kit.json");
        expect(referenced && liveKit["factory"].str == kFactoryKitNames[kFactoryKits - 1] && filesIn(kitPerformance + "/" + kClipsFolder) == 0,
               "untouched factory kits are saved as references with their digest, and the drive keeps one copy of each");
        struct stat copyBefore {}, copyAfter {};
        const std::string edmCopy = copies + "/" + kFactoryKitNames[0] + "-" + (digests.empty() ? std::string() : digests[0].substr(0, 16)) + "/kit.json";
        stat(edmCopy.c_str(), &copyBefore);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
        expect(saveKits() && stat(edmCopy.c_str(), &copyAfter) == 0 && copyAfter.st_ino == copyBefore.st_ino
               && copyAfter.st_mtim.tv_nsec == copyBefore.st_mtim.tv_nsec && copyAfter.st_mtim.tv_sec == copyBefore.st_mtim.tv_sec,
               "a second save leaves the kept copies alone");
        withKits = listPerformances(mount);
        atBoot.refreshList();
        const int kitButton = withKits.empty() ? -1 : withKits.front().button;
        waitFor([&] { return (atBoot.savedButtons() >> kitButton & 1u) != 0; });
        Rig rig3;
        expect(atBoot.load(kitButton) && waitForLoad(atBoot, PerformanceLoad::Reading) == PerformanceLoad::Ready && startLoaded(atBoot, rig3),
               "with the kits resident the performance loads");
        Sampler::Bank resident, loadedKit;
        resident.reserve(&samplePool());
        loadedKit.reserve(&samplePool());
        rig2.sampler->shareStateBank(9, resident);
        rig3.sampler->shareStateBank(9, loadedKit);
        expect(sameChunks(resident.drum[0], loadedKit.drum[0]) && sameChunks(resident.chrom, loadedKit.chrom), "and its kits share the resident kits' audio");
        waitForLoad(atBoot, PerformanceLoad::Adopted);
        {
            PerformanceStore noKits(mount, 48000);
            noKits.refreshList();
            waitFor([&] { return (noKits.savedButtons() >> kitButton & 1u) != 0; });
            Rig rig4;
            expect(noKits.load(kitButton) && waitForLoad(noKits, PerformanceLoad::Reading) == PerformanceLoad::Ready && startLoaded(noKits, rig4),
                   "without resident kits the performance loads from the drive's copies");
            Sampler::Bank fromCopy;
            fromCopy.reserve(&samplePool());
            rig4.sampler->shareStateBank(9, fromCopy);
            expect(fromCopy.drum[0].loaded && bankDigest(fromCopy) == digests[0], "and the copy holds the same audio");
            waitForLoad(noKits, PerformanceLoad::Adopted);
        }
        {
            const std::string slotKit = kitPerformance + "/sampler/slot-09/kit.json";
            std::string original;
            expect(readTextFile(slotKit, original) && original.size() > 0, "the saved edm slot has its kit file");
            JsonValue changed = jsonFile(slotKit);
            const std::string oldDigest(64, 'a');
            changed.fields["sha256"] = textValue(oldDigest);
            expect(writeWhole(slotKit, jsonText(changed) + "\n"), "a saved performance can hold an older factory digest");
            const std::string currentCopy = copies + "/" + kFactoryKitNames[0] + "-" + digests[0].substr(0, 16);
            const std::string staleCopy = copies + "/" + kFactoryKitNames[0] + "-" + oldDigest.substr(0, 16);
            expect(std::system(("cp -r " + currentCopy + " " + staleCopy).c_str()) == 0, "the drive holds an old factory copy with an old digest");
            atBoot.refreshList();
            waitFor([&] { return (atBoot.savedButtons() >> kitButton & 1u) != 0; });
            Rig rigOld;
            expect(atBoot.load(kitButton) && waitForLoad(atBoot, PerformanceLoad::Reading) == PerformanceLoad::Ready && startLoaded(atBoot, rigOld),
                   "with the new factory kit resident, an old digest loads the new resident kit");
            Sampler::Bank migrated;
            migrated.reserve(&samplePool());
            rigOld.sampler->shareStateBank(9, migrated);
            expect(migrated.drum[3].loaded && access(staleCopy.c_str(), F_OK) != 0 && access((staleCopy + "/kit.json").c_str(), F_OK) != 0 && access(currentCopy.c_str(), F_OK) == 0,
                   "the old digest uses the resident kit and its old copy is removed");
            waitForLoad(atBoot, PerformanceLoad::Adopted);
            PerformanceStore waiting(mount, 48000, { "/nowhere/*/factory-kits" });
            waiting.refreshList();
            waitFor([&] { return (waiting.savedButtons() >> kitButton & 1u) != 0; });
            expect(waiting.load(kitButton) && waitForLoad(waiting, PerformanceLoad::Reading) == PerformanceLoad::Failed,
                   "without resident kits an old digest is refused rather than loading the old copy");
            expect(writeWhole(slotKit, original), "the saved slot is put back as it was");
        }
        {
            const std::string root = mount + "/legacy-kits";
            expect(std::system(("mkdir -p " + root + " && cp -r assets/factory-kits/edm " + root + "/edm").c_str()) == 0, "a stand-in legacy factory kit is laid out");
            JsonValue legacyKit = jsonFile(root + "/edm/kit.json");
            legacyKit.fields["slots"].fields["3"].fields["sound"] = textValue("a legacy clap");
            expect(writeWhole(root + "/edm/kit.json", jsonText(legacyKit) + "\n"), "the legacy kit names a clap on pad 3");
            PerformanceStore legacy(mount, 48000, { root });
            Rig rigLegacy;
            while (!(legacy.kitsReady() & 1u) && rigLegacy.clock < 48000L * 120) {
                rigLegacy.block(0);
                legacy.captureBlock(*rigLegacy.loops, rigLegacy.sampler.get(), rigLegacy.masterPhase);
                if (rigLegacy.clock > 48000L) std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            expect((legacy.kitsReady() & 1u) && legacy.kit(0).bank.drum[0].loaded && !legacy.kit(0).bank.drum[3].loaded,
                   "a legacy factory kit's clap pad is left empty");
            removeTree(root);
        }
        for (const SavedPerformance& p : withKits) if (p.folder != first) removeTree(p.folder);
        removeTree(copies);
    }
    expect(samplePool().freeChunks() == freeBefore, "the kits' chunks all come back");
    {
        const std::string root = mount + "/shelf-kits";
        mkdir(root.c_str(), 0755);
        const ShelfPlace first{ 0, 0 }, last{ 3, 3 }, absent{ 1, 2 };
        const std::string wanted = "cp -r assets/factory-kits/lofi " + root + "/kit-07 && cp -r assets/factory-kits/percussive " + root + "/kit-22";
        expect(std::system(wanted.c_str()) == 0, "two kits stand in for the shelf's first and last");
        PerformanceStore shelf(mount, 48000, { root });
        Rig rig5;
        while (!soundShelf().hasKit(last) && rig5.clock < 48000L * 120) {
            rig5.block(0);
            shelf.captureBlock(*rig5.loops, rig5.sampler.get(), rig5.masterPhase);
            if (rig5.clock > 48000L) std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        expect(soundShelf().hasKit(first) && soundShelf().hasKit(last) && !soundShelf().hasKit(absent), "the shelf offers the kits that were read and no other");
        expect(!shelf.shelfKit(absent) && !shelf.shelfKit({}), "a kit that is not there cannot be played");
        Sampler::Bank live;
        live.reserve(&samplePool());
        for (const ShelfPlace p : { first, last }) {
            rig5.sampler->pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE, 127);
            for (int i = 0; i < 4; i++) rig5.block(0);
            const Sampler::Bank* const kit = shelf.shelfKit(p);
            if (!kit) continue;
            rig5.sampler->playBank(*kit);
            float before = 0.0f, struck = 0.0f;
            for (int i = 0; i < 100; i++) rig5.block(0);
            for (const float v : rig5.samplerOut) before = std::max(before, std::fabs(v));
            rig5.sampler->pushEvent(Sampler::EV_NOTE_ON, Sampler::BASE_NOTE, 127);
            for (int i = 0; i < 20; i++) {
                rig5.block(0);
                for (const float v : rig5.samplerOut) struck = std::max(struck, std::fabs(v));
            }
            rig5.sampler->shareLiveBank(live);
            expect(before == 0.0f && struck > 0.1f && sameChunks(live.drum[0], kit->drum[0]) && sameChunks(live.chrom, kit->chrom),
                   "a kit from the shelf is the live bank at once and shares the shelf's audio");
        }
        PerformanceControls c;
        c.patterns.resize(kPerformanceButtons + 1);
        for (NotePattern& p : c.patterns) resetPattern(p);
        expect(shelf.save(c), "a performance played on a shelf kit is saved");
        for (int i = 0; i < 20000 && shelf.status().running(); i++) {
            rig5.block(0);
            shelf.captureBlock(*rig5.loops, rig5.sampler.get(), rig5.masterPhase);
            std::this_thread::sleep_for(std::chrono::microseconds(200));
        }
        const std::vector<SavedPerformance> saved = listPerformances(mount);
        std::string text;
        JsonValue kit;
        const bool read = !saved.empty() && readTextFile(saved.front().folder + "/sampler/current/kit.json", text) && JsonValue::parse(text, kit);
        expect(shelf.state() == PerformanceSave::Done && read && kit["factory"].str == "kit-22" && kit["sha256"].str.size() == 64,
               "it names the shelf kit by its number, with its digest");
        const Sampler::Bank* const changed = shelf.shelfKit(last);
        expect(changed && rig5.sampler->drumLoaded(0), "the shelf kit's first drum is there to keep");
        {
            SamplerSound sound;
            const std::string copy = mount + "/" + kPerformancesFolder + "/" + kFactoryCopiesFolder + "/kit-22-" + kit["sha256"].str.substr(0, 16);
            expect(readKit(copy, 48000, live, sound) && bankDigest(live) == kit["sha256"].str, "the drive's own copy of the kit has the same digest");
            live.clear();
        }
        if (!saved.empty()) removeTree(saved.front().folder);
        if (changed) {
            live.shareFrom(*changed);
            live.drum[3].clear();
            rig5.sampler->playBank(live);
            live.clear();
            for (int i = 0; i < 100; i++) rig5.block(0);
            expect(shelf.save(c), "a kit with one drum less is saved");
            for (int i = 0; i < 20000 && shelf.status().running(); i++) {
                rig5.block(0);
                shelf.captureBlock(*rig5.loops, rig5.sampler.get(), rig5.masterPhase);
                std::this_thread::sleep_for(std::chrono::microseconds(200));
            }
            const std::vector<SavedPerformance> mixed = listPerformances(mount);
            SamplerSound sound;
            bool same = false;
            if (!mixed.empty()) {
                SharedClips clips(mixed.front().folder + "/" + kClipsFolder);
                same = readKit(mixed.front().folder + "/sampler/current", 48000, live, sound, &clips) && live.drum[0].loaded && !live.drum[3].loaded;
            }
            expect(shelf.state() == PerformanceSave::Done && same, "its other drums come back");
            live.clear();
            if (!mixed.empty()) removeTree(mixed.front().folder);
        }
        removeTree(mount + "/" + kPerformancesFolder + "/" + kFactoryCopiesFolder);
        removeTree(root);
        soundShelf().clear();
    }
    expect(samplePool().freeChunks() == freeBefore, "the shelf's chunks all come back");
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

    auto settled = [&] { return waitFor([&] { return !store.busy(); }); };
    expect(store.remove(0) && settled(), "the first performance is deleted");
    saved = listPerformances(mount);
    const std::string second = saved.empty() ? "" : saved[0].folder;
    expect(saved.size() == 1 && saved[0].button == 1 && access(first.c_str(), F_OK) != 0 && unfinishedFolders(mount) == 0
           && removedFolders(mount) == 1 && store.canRestoreRemoved(), "only that folder is gone, kept hidden for an undo");
    expect(store.restoreRemoved() && settled() && access(first.c_str(), F_OK) == 0 && removedFolders(mount) == 0 && store.savedButtons() == 3u
           && !store.canRestoreRemoved() && !store.restoreRemoved(), "an undo brings it back on its button, and then there is nothing to undo");
    expect(store.remove(0) && settled() && store.remove(1) && settled() && removedFolders(mount) == 1 && store.savedButtons() == 0u,
           "after two deletes only the newer one is kept");
    expect(store.restoreRemoved() && settled() && access(second.c_str(), F_OK) == 0 && access(first.c_str(), F_OK) != 0 && store.savedButtons() == 2u,
           "an undo then brings back the newer delete only");
    expect(store.remove(1) && settled() && store.canRestoreRemoved(), "a delete before a save can still be undone");
    store.save(controlsOf(rig));
    while (store.state() == PerformanceSave::Capturing) { rig.block(0); store.captureBlock(*rig.loops, rig.sampler.get(), (double)rig.phase[kFrames - 1], kFrames); }
    expect(waitForSave(store).state == PerformanceSave::Done && removedFolders(mount) == 0 && !store.canRestoreRemoved() && settled() && !store.restoreRemoved(),
           "the next save empties the trash");

    saved = listPerformances(mount);
    const std::string newest = saved.empty() ? "" : saved[0].folder;
    std::string newestText, loop;
    expect(readTextFile(newest + "/performance.json", newestText) && readTextFile(newest + "/loops/looper00.wav", loop, 64u << 20), "the newest save's manifest and first loop are read back");
    for (const float wrong : { 4e25f, -1e9f, std::nanf("") }) {
        std::string spoiled = loop;
        std::memcpy(spoiled.data() + kWavHeaderBytes + 4000, &wrong, 4);
        expect(writeWhole(newest + "/loops/looper00.wav", spoiled) && store.load(saved[0].button)
               && waitForLoad(store, PerformanceLoad::Reading) == PerformanceLoad::Failed, "a loop file with an impossible sample is refused");
        store.acknowledgeFailedLoad();
    }
    expect(writeWhole(newest + "/loops/looper00.wav", loop), "the loop is put back");
    std::string farOut = newestText;
    const size_t number = farOut.find("\"order\": ") + 9;
    farOut.replace(number, farOut.find(',', number) - number, "1e308");
    expect(writeWhole(newest + "/performance.json", farOut), "the manifest's order is spoiled");
    const std::vector<SavedPerformance> spoiledOrder = listPerformances(mount);
    expect(!spoiledOrder.empty() && spoiledOrder[0].order > 0 && spoiledOrder[0].order <= 1000000000L, "an impossible order in a manifest is held to a bound");
    expect(writeWhole(newest + "/performance.json", newestText), "the manifest is put back");

    std::vector<SavedPerformance> full;
    for (int i = 0; i < 12; i++) full.insert(full.begin(), SavedPerformance{ "", i + 1, buttonForNewPerformance(full) });
    expect(full[0].button == 1 && full[1].button == 0 && full[2].button == 9, "with every button taken, a new performance replaces the oldest one shown");

    if (argc <= 2) removeTree(mount + "/" + kPerformancesFolder);
    std::printf("%s\n", failures ? "performance-save: FAIL" : "performance-save: PASS");
    return failures ? 1 : 0;
}
