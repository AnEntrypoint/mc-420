#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <pthread.h>
#include <semaphore.h>
#include <vector>

namespace aloop {

class SurgeSynth {
public:
    static constexpr int kDials = 8;
    static constexpr int kLayers = 2;
    static constexpr int kEngines = 16;
    static constexpr int kFilterModels = 8;
    static constexpr int kMaxDepth = 3;

    SurgeSynth();
    ~SurgeSynth();

    bool init(float sampleRate, int maxVoices);
    bool startWorker(int core, int priority, int blockFrames);
    bool threaded() const { return m_threaded; }
    bool ready() const { return m_impl != nullptr; }
    void setDepth(int depth) {
        if (!m_threaded) m_depth = depth < 1 ? 1 : (depth > kMaxDepth ? kMaxDepth : depth);
    }
    void setRandomSeed(uint32_t seed) { m_seed = seed; }
    void setWorkerStall(uint32_t job, long ns) {
        m_stallJob.store(job, std::memory_order_relaxed);
        m_stallNs.store(ns, std::memory_order_relaxed);
    }

    void noteOn(int note, int velocity);
    void noteOff(int note);
    void allNotesOff();
    void pitchBend(int value);
    void modWheel(int value);
    void sustain(bool down);
    void setDial(int layer, int dial, float v01);
    void setEngaged(bool on);

    void scheduleNoteOn(int offset, int note, int velocity);
    void scheduleNoteOff(int offset, int note);
    int scheduleLeadSamples(int blockFrames) const {
        return (m_threaded && blockFrames == m_workFrames ? m_depth * blockFrames : 0) - m_blockSize / 2;
    }

    void render(float* out, int n);

    bool engaged() const { return m_engaged.load(std::memory_order_relaxed); }
    float peak() const { return m_peak.load(std::memory_order_relaxed); }
    int activeVoices() const { return m_voices.load(std::memory_order_relaxed); }
    int voiceCap() const { return m_capPublished.load(std::memory_order_relaxed); }
    float load() const { return m_loadPublished.load(std::memory_order_relaxed); }
    uint32_t shedVoices() const { return m_shed.load(std::memory_order_relaxed); }
    uint32_t lateBlocks() const { return m_late.load(std::memory_order_relaxed); }
    void setWaitForWorker(bool wait) { m_waitForWorker = wait; }

    static void setDefaultDial(int layer, int dial, float v01);
    static float defaultDial(int layer, int dial);
    static const char* dialName(int layer, int dial);

    struct Impl;

private:
    struct Event { uint8_t type; uint8_t a; uint8_t b; float v; };
    static constexpr uint32_t kQueue = 512;
    struct TimedEvent { int offset; Event event; };
    struct QueueEnds { uint32_t untimed; uint32_t timed; };
    bool push(const Event& e);
    void pushTimed(int offset, const Event& e);
    QueueEnds queueEnds() const { return { m_head.load(std::memory_order_acquire), m_timedHead.load(std::memory_order_acquire) }; }
    void drain(uint32_t end);
    void applyTimedBefore(int offset, uint32_t end);
    void applyTimed(uint32_t end);
    void apply(const Event& e);
    void renderDirect(float* out, int n, QueueEnds ends);
    bool skipsWithoutRender(QueueEnds ends) const;
    static float absPeak(const float* x, int n);
    void govern(double seconds, int n);
    static void* workerMain(void* self);

    std::unique_ptr<Impl> m_impl;
    Event m_queue[kQueue];
    std::atomic<uint32_t> m_head{0};
    std::atomic<uint32_t> m_tail{0};
    TimedEvent m_timedQueue[kQueue];
    std::atomic<uint32_t> m_timedHead{0};
    std::atomic<uint32_t> m_timedTail{0};
    std::atomic<bool> m_engaged{false};
    std::atomic<float> m_peak{0.0f};
    std::atomic<int> m_voices{0};
    float m_gain = 0.0f;
    float m_gainTarget = 0.0f;
    float m_gainStep = 0.0f;
    float m_block[64] = {};
    int m_pos = 0;
    int m_quietSamples = 0;
    int m_blockSize = 0;
    bool m_threaded = false;
    bool m_pending[kMaxDepth] = {};
    int m_depth = kMaxDepth;
    uint32_t m_seed = 0;
    int m_callSlot = 0;
    uint32_t m_postSeq = 0;
    uint32_t m_consumeSeq = 0;
    uint32_t m_workSeq = 0;
    QueueEnds m_jobEnd[kMaxDepth] = {};
    bool m_waitForWorker = false;
    long m_graceNs = 0;
    std::atomic<bool> m_workerIdle{false};
    std::atomic<uint32_t> m_late{0};
    std::atomic<uint32_t> m_stallJob{0};
    std::atomic<long> m_stallNs{0};
    std::atomic<bool> m_stop{false};
    pthread_t m_thread{};
    sem_t m_go;
    sem_t m_done;
    int m_workFrames = 0;
    int m_workerCore = -1;
    float m_sampleRate = 48000.0f;
    int m_maxVoices = 1;
    int m_cap = 1;
    int m_overBlocks = 0;
    int m_underBlocks = 0;
    double m_loadAvg = 0.0;
    double m_loadFast = 0.0;
    int m_cooldown = 0;
    std::atomic<int> m_capPublished{0};
    std::atomic<float> m_loadPublished{0.0f};
    std::atomic<uint32_t> m_shed{0};
    std::vector<float> m_work[kMaxDepth];
    std::vector<float> m_delivered;
    bool m_concealed = false;
    void deliver(float* out, int n, const float* src);
    void conceal(float* out, int n);
};

}
