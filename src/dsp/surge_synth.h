#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <pthread.h>
#include <semaphore.h>
#include <thread>
#include <vector>

#include "synth_patch.h"

namespace aloop {

class SurgeSynth {
public:
    static constexpr int kDials = synthpatch::kLayerDials;
    static constexpr int kLayers = synthpatch::kLayers;
    static constexpr int kPatchDials = synthpatch::kDials;
    static constexpr int kEngines = synthpatch::kEngines;
    static constexpr int kFilterModels = synthpatch::kFilterTypes;
    static constexpr int kMaxDepth = 3;
    static constexpr int kProbeVoices = 8;
    static constexpr int kProbeBlocks = 200;
    static constexpr double kInlineShareOfPeriod = 0.5;

    SurgeSynth();
    ~SurgeSynth();

    bool init(float sampleRate, int maxVoices);
    bool startWorker(int core, int priority, int blockFrames);
    bool threaded() const { return m_threaded && !m_inline; }
    bool ready() const { return m_impl != nullptr; }
    void setDepth(int depth) {
        if (!m_threaded) m_depth = depth < 1 ? 1 : (depth > kMaxDepth ? kMaxDepth : depth);
    }
    int depth() const { return m_depthPublished.load(std::memory_order_relaxed); }
    float leastSpareUs() const { return m_leastSpareUs.load(std::memory_order_relaxed); }
    uint32_t notesHeldBack() const { return m_notesHeldBack.load(std::memory_order_relaxed); }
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
    void setTempo(float bpm) { m_bpm.store(bpm, std::memory_order_relaxed); }

    float dial(int layer, int dial) const;
    int knobDial(int layer, int knob) const { return synthpatch::knobDialAt(layer, sound(), knob); }
    const char* knobName(int layer, int knob) const { return patchDialName(knobDial(layer, knob)); }
    float knobBase(int layer, int knob) const { return knobOf(layer, knob, m_patch.base(knobDial(layer, knob))); }
    SweetTravel travel(int layer, int knob) const { return synthpatch::travelAt(layer, sound(), knob); }
    static bool hasPatchDial(int n) { return synthpatch::Patch::has(n); }
    static const char* patchDialName(int n) { return synthpatch::Patch::dialName(n); }
    float patchDial(int n) const { return m_patch.value(n); }
    float patchDialBase(int n) const { return m_patch.base(n); }
    int patchDialText(int n, char* out, size_t room) const { return m_patch.text(n, out, room); }
    void setPatchDial(int n, float v01);
    void stepFamily(int by) { recallSound(m_patch.familyBy(by)); }
    void stepSound(int by) { recallSound(m_patch.soundBy(by)); }
    void soundAsItCame() { recallSound(m_patch.sound(), m_patch.shape()); }
    void recallSound(int index, int shape = 0) { recallPatch(synthpatch::Patch::baseOf(index, shape)); }
    void nextShape() { recallSound(sound(), (shape() + 1) % kSoundShapes); }
    int shape() const { return m_patch.shape(); }
    const char* shapeName() const { return m_patch.shapeName(); }
    void recallPatch(const synthpatch::State& state);
    synthpatch::State patchState() const { return m_patch.state(); }
    int sound() const { return m_patch.sound(); }
    static int soundCount() { return synthpatch::Patch::soundCount(); }
    const char* soundName() const { return m_patch.soundName(); }
    const char* familyName() const { return m_patch.familyName(); }
    unsigned patchChanges() const { return m_patch.changes(); }

    void scheduleNoteOn(int offset, int note, int velocity);
    void scheduleNoteOff(int offset, int note);
    int scheduleLeadSamples(int blockFrames) const {
        return (blockFrames == m_workFrames ? kMaxDepth * blockFrames : 0) - m_blockSize / 2;
    }

    void render(float* out, int n);
    void noteGraphWork(double graphNs, double periodNs);

    void setInlineProbe(bool on) { m_inlineProbe = on; }
    void keepEveryVoice() { m_governs = false; }
    void pinInline() {
        m_inlineForced = true;
        m_inlinePinned = true;
    }
    void forceInlineFallback() { m_fallbackForced = true; }
    bool inlineRender() const { return m_inlinePublished.load(std::memory_order_relaxed); }
    double probeP999Ns() const { return m_probeP999Ns.load(std::memory_order_acquire); }
    double graphP999Ns() const { return m_graphP999Published.load(std::memory_order_relaxed); }
    uint64_t inlineFallbacks() const { return m_inlineFallbacks.load(std::memory_order_relaxed); }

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
    static int engineAt(float v01) { return v01 <= 0.0f ? 0 : v01 >= 1.0f ? kEngines - 1 : (int)(v01 * (float)kEngines); }
    static const char* dialName(int layer, int dial);

    struct Impl;

private:
    struct Event { uint8_t type; uint8_t a; uint8_t b; float v; };
    static constexpr uint32_t kQueue = 512;
    static constexpr int kGraphBins = 256;
    static constexpr double kGraphWindowSeconds = 3.0;
    struct TimedEvent { int offset; Event event; };
    struct QueueEnds { uint32_t untimed; uint32_t timed; };
    void sayTaken(QueueEnds ends);
    QueueEnds m_saidTaken{ 0, 0 };
    struct Job { QueueEnds ends; uint32_t startsAtLeast; int64_t dueNs; };
    bool push(const Event& e);
    void sendPatchDial(int n, float v01);
    float knobOf(int layer, int knob, float place) const { return travel(layer, knob).knobAt(synthpatch::Patch::toDial(knobDial(layer, knob), place)); }
    float placeOf(int layer, int knob, float turned) const { return synthpatch::Patch::fromDial(knobDial(layer, knob), travel(layer, knob).valueAt(turned)); }
    void pushTimed(int offset, const Event& e);
    QueueEnds queueEnds() const { return { m_head.load(std::memory_order_acquire), m_timedHead.load(std::memory_order_acquire) }; }
    void drain(uint32_t end, uint32_t startsAtLeast);
    bool hasTimeForANote() const;
    void expectTheDearestNote();
    void learnFromBlock(double blockNs);
    QueueEnds dueAt(QueueEnds now, int depth) const;
    bool nothingInFlight(QueueEnds due) const;
    void keepRoomForThisSound(QueueEnds now);
    void applyTimedBefore(int offset, uint32_t end);
    void applyTimed(uint32_t end);
    void apply(const Event& e);
    void renderDirect(float* out, int n, QueueEnds ends, uint32_t startsAtLeast);
    void renderInline(float* out, int n, QueueEnds due);
    bool quiescentForInline(QueueEnds now) const;
    void enterInline();
    void fallBackToWorker(const float* lastOut, int n);
    void orderWhatIsNext();
    void order(QueueEnds now, int blocksAhead);
    QueueEnds seenInTimeFor(int blocksAhead) const;
    double workBlockNs() const;
    void refillGap(float* out, int n);
    void decideInline();
    double inlineLoadLimit() const;
    double graphWindowP999Ns() const;
    void probeInlineHeadroom(int core, int blockFrames);
    bool skipsWithoutRender(QueueEnds ends) const;
    static float absPeak(const float* x, int n);
    void govern(double seconds, int n);
    static void* workerMain(void* self);

    std::unique_ptr<Impl> m_impl;
    synthpatch::Patch m_patch;
    std::atomic<float> m_bpm{120.0f};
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
    bool m_pending[kMaxDepth + 1] = {};
    int m_orderedAhead = 0;
    int m_depth = kMaxDepth;
    uint32_t m_seed = 0;
    int m_callSlot = 0;
    uint32_t m_postSeq = 0;
    uint32_t m_consumeSeq = 0;
    uint32_t m_workSeq = 0;
    Job m_job[kMaxDepth] = {};
    int64_t m_mustEndNs = 0;
    double m_noteStartNs = 0.0;
    double m_noteFirstBlockNs = 0.0;
    double m_blockNs = 0.0;
    int m_startedInBlock = 0;
    bool m_wasLate = false;
    std::atomic<bool> m_isTight{false};
    bool m_deeperForASound = false;
    int m_tightSound = -1;
    std::atomic<int> m_depthPublished{kMaxDepth};
    std::atomic<float> m_leastSpareUs{0.0f};
    std::atomic<uint32_t> m_notesHeldBack{0};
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
    bool m_inline = false;
    bool m_inlineWanted = false;
    bool m_inlineForced = false;
    bool m_fallbackForced = false;
    bool m_inlinePinned = false;
    bool m_fallenBack = false;
    bool m_inlineDecided = false;
    bool m_inlineProbe = true;
    bool m_announces = true;
    bool m_governs = true;
    bool m_arenaRender = true;
    int m_refillBlocks = 0;
    int m_refilled = 0;
    uint32_t m_renderCalls = 0;
    QueueEnds m_seen[kMaxDepth + 1] = {};
    double m_lastRenderNs = 0.0;
    double m_periodNs = 0.0;
    double m_inlineLimit = 0.0;
    uint32_t m_graphBins[kGraphBins] = {};
    uint32_t m_graphCount = 0;
    double m_graphPrevWindowNs = -1.0;
    double m_graphP999Ns = -1.0;
    std::atomic<bool> m_inlinePublished{false};
    std::atomic<double> m_probeP999Ns{-1.0};
    std::atomic<double> m_graphP999Published{-1.0};
    std::atomic<uint64_t> m_inlineFallbacks{0};
    std::thread m_probe;
    void deliver(float* out, int n, const float* src);
    void conceal(float* out, int n);
};

}
