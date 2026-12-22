#ifndef ALOOP_PERFORMANCE_STORE_H
#define ALOOP_PERFORMANCE_STORE_H

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "../control/sampler_sound.h"
#include "../dsp/loop_engine.h"
#include "../dsp/note_pattern.h"
#include "performance_audio.h"
#include "performance_files.h"
#include "save_status.h"

namespace aloop {

constexpr int kPerformanceButtons = 10;
constexpr const char* kPerformancesFolder = "aloop-performances";
constexpr int kFactoryKits = 5;
constexpr const char* kFactoryKitNames[kFactoryKits] = { "edm", "psytrance", "lofi", "boombap", "percussive" };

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

bool readKit(const std::string& folder, int sampleRate, Sampler::Bank& bank, SamplerSound& sound);
std::vector<SavedPerformance> listPerformances(const std::string& mountPoint);
int buttonForNewPerformance(const std::vector<SavedPerformance>& saved);

class PerformanceStore {
public:
    PerformanceStore(std::string mountPoint, int sampleRate, std::vector<std::string> kitFolders = {});
    ~PerformanceStore();

    bool save(const PerformanceControls& controls);
    void captureBlock(const LoopEngine& loops, const Sampler* sampler, double masterPhase);

    PerformanceSave state() const { return m_state.load(std::memory_order_acquire); }
    void refreshList();
    uint32_t savedButtons() const { return m_savedButtons.load(std::memory_order_acquire); }
    bool load(int button);
    bool remove(int button);
    PerformanceLoad loadState() const { return m_load.load(std::memory_order_acquire); }
    int requestedButton() const { return m_requestedButton; }
    const PerformanceControls& loadedControls() const { return m_snapshot->controls; }
    void adopt(const LooperParamSlots& slots);
    const LooperParamSlots& looperSlots() const { return m_looperSlots; }
    uint32_t kitsReady() const { return m_kitsReady.load(std::memory_order_acquire); }
    FactoryKit& kit(int k) { return m_kits[k]; }
    void acknowledgeFailedLoad();
    void releaseAdopted();
    AdoptStep adoptBlock(LoopEngine& loops, Sampler* sampler, int frames);

    SaveStatus status() const { return SaveStatus{ state(), m_progress.permille(), m_attempts.load(std::memory_order_relaxed) }; }

private:
    static_assert(Sampler::STATE_SLOTS == kPerformanceButtons && Sampler::PRESET_COPIES == kPerformanceButtons,
                  "every arrangement button has one sampler state and one stored drum");
    static constexpr int kShareLiveStep = LoopEngine::kLoopers;
    static constexpr int kShareStatesStep = kShareLiveStep + 1;
    static constexpr int kShareDrumsStep = kShareStatesStep + kPerformanceButtons;
    static constexpr int64_t kLongestSettleFrames = 70 * 48000;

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
    static constexpr int kLongestFadeFrames = 960;
    static constexpr int kKitDelayFrames = 48000;
    static constexpr int kKitSearches = 60;

    bool busy() const { return status().running() || loadState() != PerformanceLoad::Idle || m_removing.load(std::memory_order_acquire); }
    void listSaved();
    void searchKits();
    void requestKitsOnceAudioRuns();
    std::string folderOnButton(int button) const;
    bool readPerformance(const std::string& folder);
    bool readTake(const std::string& folder, const JsonValue& entry);

    bool beginCapture(const LoopEngine& loops, double masterPhase);
    void signalWorker(uint32_t flag);
    void workerLoop();
    bool driveMounted() const;
    bool driveHasHeadroom(uint64_t bytesNeeded) const;
    uint64_t bytesToWrite() const;
    bool writePerformance();
    bool writeLoops(const std::string& folder, std::string& manifest);
    bool writeKit(const std::string& folder, const Sampler::Bank& bank, const SamplerSound& sound, int pattern);
    bool readPattern(const std::string& folder, int pattern);
    std::string manifestHead(long order, int button) const;

    std::string m_mountPoint;
    int m_sampleRate;
    std::unique_ptr<Snapshot> m_snapshot;
    std::vector<std::string> m_kitFolders;
    FactoryKit m_kits[kFactoryKits];
    std::atomic<uint32_t> m_kitsReady{0};
    int m_kitSearchesLeft = 0;
    int m_kitDelayFrames = 0;
    std::vector<SavedPerformance> m_saved;
    std::atomic<uint32_t> m_savedButtons{0};
    std::atomic<PerformanceLoad> m_load{PerformanceLoad::Idle};
    std::atomic<bool> m_removing{false};
    int m_requestedButton = -1;
    LooperParamSlots m_looperSlots{};
    int m_fadeFrames = 0;
    int m_step = -1;
    int64_t m_settleFramesLeft = 0;
    SaveProgress m_progress;
    std::atomic<PerformanceSave> m_state{PerformanceSave::Idle};
    std::atomic<uint32_t> m_attempts{0};
    std::atomic<uint32_t> m_workerSignal{0};
    std::thread m_worker;
};

}

#endif
