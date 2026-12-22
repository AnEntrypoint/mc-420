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
#include "performance_audio.h"
#include "save_status.h"

namespace aloop {

constexpr int kPerformanceButtons = 10;
constexpr const char* kPerformancesFolder = "aloop-performances";

struct ButtonContent {
    bool hasArrangement = false;
    uint32_t arrangement = 0;
    bool hasState = false;
    int drumKey = -1;
    SamplerSound sound;
};

struct PerformanceControls {
    double bpm = 0.0;
    double beats = 0.0;
    long masterLen = 0;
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

std::vector<SavedPerformance> listPerformances(const std::string& mountPoint);
int buttonForNewPerformance(const std::vector<SavedPerformance>& saved);

class PerformanceStore {
public:
    PerformanceStore(std::string mountPoint, int sampleRate);
    ~PerformanceStore();

    bool save(const PerformanceControls& controls);
    void captureBlock(const LoopEngine& loops, const Sampler* sampler, double masterPhase);

    PerformanceSave state() const { return m_state.load(std::memory_order_acquire); }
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

    bool beginCapture(const LoopEngine& loops, double masterPhase);
    void signalWorker(uint32_t flag);
    void workerLoop();
    bool driveMounted() const;
    bool driveHasHeadroom(uint64_t bytesNeeded) const;
    uint64_t bytesToWrite() const;
    bool writePerformance();
    bool writeLoops(const std::string& folder, std::string& manifest);
    bool writeKit(const std::string& folder, const Sampler::Bank& bank, const SamplerSound& sound);
    std::string manifestHead(long order, int button) const;

    std::string m_mountPoint;
    int m_sampleRate;
    std::unique_ptr<Snapshot> m_snapshot;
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
