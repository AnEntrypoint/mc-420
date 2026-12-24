#ifndef ALOOP_PERFORMANCE_STORE_H
#define ALOOP_PERFORMANCE_STORE_H

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../control/sampler_sound.h"
#include "../dsp/loop_balance.h"
#include "loop_lanes.h"
#include "../dsp/loop_engine.h"
#include "../dsp/note_pattern.h"
#include "folder_watch.h"
#include "performance_audio.h"
#include "performance_files.h"
#include "save_status.h"
#include "../control/sound_shelf.h"

namespace aloop {

constexpr int kPerformanceButtons = 10;
constexpr const char* kPerformancesFolder = "aloop-performances";
constexpr const char* kRemovedPrefix = ".trash-";
constexpr const char* kFactoryCopiesFolder = ".factory-kits";
constexpr const char* kClipsFolder = "clips";
constexpr int kManifestFormat = 2;
constexpr int kFactoryKits = 5;
constexpr const char* kFactoryKitNames[kFactoryKits] = { "edm", "psytrance", "lofi", "boombap", "percussive" };
constexpr int kResidentKits = kFactoryKits + kShelfFamilies * kKitsInAFamily;
static_assert(kResidentKits <= 32, "one bit of a word stands for each kit");
std::string residentKitName(int kit);
constexpr int residentKitOf(ShelfPlace p) { return p.family >= 0 ? kFactoryKits + p.family * kKitsInAFamily + p.place : -1; }

struct FactoryKit {
    Sampler::Bank bank;
    SamplerSound sound;
};

struct ButtonContent {
    bool hasArrangement = false;
    uint32_t arrangement = 0;
    bool hasState = false;
    int drumKey = -1;
    SamplerSound sound;
};

struct LooperParamSlots {
    int play[LoopEngine::kLoopers];
    int volume[LoopEngine::kLoopers];
    int sidechain[LoopEngine::kLoopers];
    int latencyBias[LoopEngine::kLoopers];
};

struct PerformanceControls {
    static constexpr int kCurrentPattern = kPerformanceButtons;
    std::vector<NotePattern> patterns;
    double bpm = 0.0;
    double beats = 0.0;
    long masterLen = 0;
    uint32_t loops = 0;
    uint32_t playing = 0;
    uint32_t sidechain = 0;
    float volume[LoopEngine::kLoopers] = {};
    LoopBalance balance;
    StoredMoves moves;
    SamplerSound sound;
    ButtonContent button[kPerformanceButtons];
};

struct SavedPerformance {
    std::string folder;
    long order = 0;
    int button = -1;
};

enum class PerformanceLoad : uint8_t { Idle, Reading, Ready, Fading, Adopted, Failed };
enum class AdoptStep : uint8_t { None, Fading, Adopted };

struct PhrasePosition {
    double phase = 0.0;
    double length = 0.0;
    double advance = 1.0;
};

class SharedClips {
public:
    explicit SharedClips(std::string folder = "") : m_folder(std::move(folder)) {}
    bool read(const std::string& name, int sampleRate, float gain, Sampler::Clip& out);
    const std::string& folder() const { return m_folder; }

private:
    std::string m_folder;
    std::map<std::string, const Sampler::Clip*> m_read;
};

class StrokeShelf {
public:
    const Strokes* read(const std::string& folder, const JsonValue& entry, int sampleRate);

private:
    std::map<std::string, Strokes> m_kept;
};

bool readKit(const std::string& folder, int sampleRate, Sampler::Bank& bank, SamplerSound& sound, SharedClips* clips = nullptr, StrokeShelf* strokes = nullptr);
std::string bankDigest(const Sampler::Bank& bank);
std::vector<SavedPerformance> listPerformances(const std::string& mountPoint);
int buttonForNewPerformance(const std::vector<SavedPerformance>& saved);

class PerformanceStore {
public:
    PerformanceStore(std::string mountPoint, int sampleRate, std::vector<std::string> kitFolders = {});
    ~PerformanceStore();

    bool save(const PerformanceControls& controls);
    void captureBlock(const LoopEngine& loops, const Sampler* sampler, double masterPhase, int frames = LoopEngine::kSteadyBlock / 2);

    PerformanceSave state() const { return m_state.load(std::memory_order_acquire); }
    void refreshList();
    uint32_t savedButtons() const { return m_savedButtons.load(std::memory_order_acquire); }
    bool load(int button);
    bool remove(int button);
    bool restoreRemoved();
    bool canRestoreRemoved() const { return m_removedHeld.load(std::memory_order_acquire); }
    PerformanceLoad loadState() const { return m_load.load(std::memory_order_acquire); }
    int requestedButton() const { return m_requestedButton; }
    const PerformanceControls& loadedControls() const { return m_snapshot->controls; }
    void adopt(const LooperParamSlots& slots);
    const LooperParamSlots& looperSlots() const { return m_looperSlots; }
    uint32_t kitsReady() const { return m_kitsReady.load(std::memory_order_acquire); }
    FactoryKit& kit(int k) { return m_kits[k]; }
    const Sampler::Bank* shelfKit(ShelfPlace p) const;
    const SamplerSound& shelfKitSound(ShelfPlace p) const { return m_residentSounds[residentKitOf(p)]; }
    void acknowledgeFailedLoad();
    void releaseAdopted();
    AdoptStep adoptBlock(LoopEngine& loops, Sampler* sampler, int frames);
    AdoptStep adoptBlock(LoopEngine& loops, Sampler* sampler, int frames, const PhrasePosition& phrase);
    int adoptedAtFrame() const { return m_adoptedAtFrame; }

    SaveStatus status() const { return SaveStatus{ state(), m_progress.permille(), m_attempts.load(std::memory_order_relaxed) }; }
    bool busy() const { return status().running() || loadState() != PerformanceLoad::Idle || m_removing.load(std::memory_order_acquire); }

private:
    static_assert(Sampler::STATE_SLOTS == kPerformanceButtons && Sampler::PRESET_COPIES == kPerformanceButtons,
                  "every arrangement button has one sampler state and one stored drum");
    static constexpr int kShareLiveStep = LoopEngine::kLoopers;
    static constexpr int kShareStatesStep = kShareLiveStep + 1;
    static constexpr int kShareDrumsStep = kShareStatesStep + kPerformanceButtons;
    static constexpr int64_t kLongestSettleSeconds = 70;

    struct Snapshot {
        PerformanceControls controls;
        LoopEngine::StoredTake take[LoopEngine::kLoopers];
        bool hasTake[LoopEngine::kLoopers] = {};
        Sampler::Bank live;
        Sampler::Bank state[kPerformanceButtons];
        Sampler::Clip drum[kPerformanceButtons];

        void clear();
        bool empty() const;
        bool buttonHasAudio(int button) const { return !state[button].empty() || drum[button].loaded; }
    };

    static constexpr uint32_t kWriteRequested = 1u;
    static constexpr uint32_t kStopRequested = 2u;
    static constexpr uint32_t kListRequested = 4u;
    static constexpr uint32_t kLoadRequested = 8u;
    static constexpr uint32_t kRemoveRequested = 16u;
    static constexpr uint32_t kReleaseRequested = 32u;
    static constexpr uint32_t kKitsRequested = 64u;
    static constexpr uint32_t kRestoreRequested = 128u;
    static constexpr int kLongestFadeFrames = 960;
    static constexpr size_t kFactoryCopyDigestChars = 16;

    struct ClipIdentity {
        std::vector<const void*> chunks;
        int origin = 0;
        int len = 0;
        bool operator<(const ClipIdentity& other) const {
            if (origin != other.origin) return origin < other.origin;
            if (len != other.len) return len < other.len;
            return chunks < other.chunks;
        }
    };

    struct ClipPlan {
        std::map<ClipIdentity, std::string> names;
        std::vector<std::pair<const Sampler::Clip*, std::string>> files;
        std::map<const Strokes*, std::string> strokes;
        int factoryOfLive = -1;
        int factoryOfState[kPerformanceButtons] = {};
        uint32_t factoryCopiesMissing = 0;
        uint64_t bytes = 0;

        void name(const Sampler::Clip& clip, const std::string& wanted);
        std::string nameOf(const Sampler::Clip& clip) const;
        std::string strokesOf(const Sampler::Clip& clip) const;
    };

    static ClipIdentity identityOf(const Sampler::Clip& clip);

    void listSaved();
    void lookForKits();
    void readKits(const std::string& root);
    bool readResidentKit(const std::string& root, int k);
    void waitForWork();
    void requestKitsOnceAudioRuns(int frames);
    void removeFolder();
    void restoreFolder();
    std::string performancesRoot() const { return m_mountPoint + "/" + kPerformancesFolder; }
    std::string factoryCopyFolder(int kit, const std::string& digest) const;
    int factoryKitOf(const Sampler::Bank& bank) const;
    bool factoryCopyIntact(int kit);
    bool readBank(const std::string& folder, Sampler::Bank& bank, SamplerSound& sound, SharedClips& clips);
    double framesToPhraseTop(const PhrasePosition& phrase, int frames) const;
    AdoptStep finishAdoption(LoopEngine& loops, Sampler* sampler);
    std::string folderOnButton(int button) const;
    bool readPerformance(const std::string& folder);
    bool readTake(const std::string& folder, const JsonValue& entry);

    bool beginCapture(const LoopEngine& loops, double masterPhase);
    void signalWorker(uint32_t flag);
    void workerLoop();
    bool driveMounted() const;
    bool driveHasHeadroom(uint64_t bytesNeeded) const;
    void planClips();
    uint64_t bytesToWrite() const;
    bool writePerformance();
    bool writeLoops(const std::string& folder, std::string& manifest);
    bool writeClips(const std::string& folder);
    bool writeFactoryCopies();
    bool writeKit(const std::string& folder, const Sampler::Bank& bank, int factory, const SamplerSound& sound, int pattern);
    bool writeKitClips(const std::string& folder, const Sampler::Bank& bank, const SamplerSound& sound);
    bool readPattern(const std::string& folder, int pattern);
    std::string manifestHead(long order, int button) const;

    std::string m_mountPoint;
    int m_sampleRate;
    std::unique_ptr<Snapshot> m_snapshot;
    std::vector<std::string> m_kitFolders;
    FactoryKit m_kits[kFactoryKits];
    Sampler::Bank m_residentKits[kResidentKits];
    SamplerSound m_residentSounds[kResidentKits];
    std::string m_kitDigests[kResidentKits];
    uint32_t m_factoryCopiesIntact = 0;
    std::atomic<uint32_t> m_kitsReady{0};
    FolderWatch m_kitWatch;
    bool m_kitsWanted = false;
    int64_t m_kitDelayFrames = 0;
    ClipPlan m_plan;
    StrokeShelf m_strokes;
    std::vector<SavedPerformance> m_saved;
    std::atomic<uint32_t> m_savedButtons{0};
    std::atomic<PerformanceLoad> m_load{PerformanceLoad::Idle};
    std::atomic<bool> m_removing{false};
    std::atomic<bool> m_removedHeld{false};
    int m_requestedButton = -1;
    LooperParamSlots m_looperSlots{};
    int m_fadeFrames = 0;
    int m_adoptedAtFrame = 0;
    int m_step = -1;
    int64_t m_settleFramesLeft = 0;
    SaveProgress m_progress;
    std::atomic<PerformanceSave> m_state{PerformanceSave::Idle};
    std::atomic<uint32_t> m_attempts{0};
    std::atomic<uint32_t> m_workerSignal{0};
    int m_wakeFd = -1;
    std::thread m_worker;
};

}

#endif
