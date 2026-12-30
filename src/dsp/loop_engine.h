#ifndef ALOOP_LOOP_ENGINE_H
#define ALOOP_LOOP_ENGINE_H

#include "../control/loop_strip.h"
#include "loop_colour.h"
#include "loop_reader.h"
#include "loop_space.h"
#include "sample_pool.h"
#include "volume_shaper.h"

#include <cstdint>
#include <cstdio>

namespace aloop {

class LoopEngine {
public:
    static constexpr int kLoopers = 20;
    static constexpr int kMaxLen = 48000 * 60;
    static constexpr int kSeam = 240;
    static constexpr int kLongestLoop = kMaxLen - kSeam - 4;
    static constexpr int kSteadyBlock = 128;
    static constexpr double kStopFadeStep = 1.0 / kSeam;
    static constexpr int kMaxBlock = 4096;
    static constexpr int kGatherTaps = 4 * kSteadyBlock;
    static constexpr int kArmLeadSamples = 4096;
    static constexpr double kBeatsOfALoopWithoutAGrid = 4.0;
    static constexpr double kSixteenthsOfALoopWithoutAGrid = 16.0;
    static constexpr double kSixteenthsOfABeat = 4.0;
    static constexpr int kSearchesPerBlock = 2;

    struct Inputs {
        const float* prevFiltIn;
        const double* masterPhase;
        float clearAll;
        float effSpeed;
        float manualSpeed;
        float masterLen;
        float sidechainEnv;
        float recordedBeats;
        float foldNow;
        const VolumeEffects* effects = nullptr;
        const LoopStrip* strip = nullptr;
        LoopSends* sends = nullptr;
        int masterLooper = -1;
        float glide = 0.0f;
        float brake = 0.0f;
    };

    struct Looper {
        float rec = 0.0f;
        float play = 0.0f;
        float vol = 1.0f;
        float sidechainSrc = 0.0f;
        float finishReq = 0.0f;
        float finishTarget = 0.0f;
        float latencyBias = 0.0f;
        float erase = 0.0f;

        float level = 0.0f;
        float writeIdx = 0.0f;
        float wrapLen = 0.0f;
        float readPos = 0.0f;
        float stateFlags = 0.0f;

        double fin = 0.0;
        double act = 0.0;
        int widx = 0;
        int tailEnd = -1;
        double wlen = 0.0;
        double rsm = 0.0;
        double coff = 0.0;
        double rpos = 0.0;
        double gate = 0.0;
        double s = 0.0;
        double v = 0.0;
        double fold = 0.0;
        float recPrev = 0.0f;
        float levelPeak = 0.0f;
        double audible = 0.0;
        bool soloSilent = false;
        double volHeard = 1.0;
        double volStep = 0.0;
        float volAim = 1.0f;
        int volFadeLeft = 0;
        uint32_t takeSerial = 0;
        bool finished = false;
        int armLead = 0;
        float armedOnGrid = 0.0f;
        double armLeadPhasePerSample = 0.0;

        PoolTrack track;
    };

    enum class TakeState : uint8_t { Empty, Recording, Settling, Settled };

    struct GridMark {
        uint32_t firstLoop = 0;
        uint32_t tops = 0;
        int64_t turns = 0;
        double run = 0.0;
        double phase = 0.0;
        double ahead = 0.0;
        float masterLen = 0.0f;
    };

    struct StoredTake {
        PoolTrack track;
        GridMark mark;
        uint32_t serial = 0;
        int tailEnd = -1;
        double wlen = 0.0;
        double rsm = 0.0;
        double coff = 0.0;
        double rposAtTop = 0.0;
        double s = 1.0;
        double v = 1.0;
        float latencyBias = 0.0f;
        bool silent = false;
        int stillWithoutItsEnd = -1;
    };

    explicit LoopEngine(SamplePool* pool);

    TakeState takeState(int looper) const;
    void describeTake(int looper, double masterPhase, StoredTake& out) const;
    bool shareTake(int looper, StoredTake& out) const;
    bool describeRunningTake(int looper, double length, double masterPhase, StoredTake& out) const;
    bool writesItsTail(int looper) const;
    bool silent() const;
    void adoptTake(int looper, StoredTake& take);
    void catchUpWithTheGrid(int looper, double masterPhase, StoredTake& take) const;
    bool firstLoopWasAway(const StoredTake& take) const { return take.mark.firstLoop != m_grid.firstLoop && take.mark.masterLen >= 0.5f && (m_masterLen < 0.5f || m_masterLen == take.mark.masterLen); }
    void leadArm(int looper, int samplesBeforeBlock, double masterPhasePerSample);

    struct Top {
        double phaseBefore;
        double phaseNow;
        double phaseAtTop;
    };
    void startEveryLoopAtTheTop(const Top& top);

    struct LooperControls {
        float play;
        float vol;
        float sidechainSrc;
        float latencyBias;
    };

    bool holdsTake(int looper) const { return !m_loopers[looper].track.empty() || m_loopers[looper].finished; }
    uint32_t takeSerial(int looper) const { return m_loopers[looper].takeSerial; }
    LooperControls controlsOf(int looper) const {
        const Looper& L = m_loopers[looper];
        return LooperControls{ L.play, L.vol, L.sidechainSrc, L.latencyBias };
    }
    double readPosition(int looper) const { return m_loopers[looper].rpos; }
    void resumeTake(int looper, StoredTake& take, double readPosition) {
        adoptTake(looper, take);
        m_loopers[looper].rpos = readPosition;
        m_loopers[looper].latencyBias = take.latencyBias;
    }
    void resumeMasterPhase(double masterPhase) { m_masterPhasePrev = masterPhase; }

    template <class UI>
    void buildUserInterface(UI* ui) {
        ui->openVerticalBox("loop");
        char label[24];
        for (int i = 0; i < kLoopers; i++) {
            Looper& L = m_loopers[i];
            snprintf(label, sizeof label, "looper%2d", i);
            ui->openVerticalBox(label);
            ui->addButton("rec", &L.rec);
            ui->addCheckButton("play", &L.play);
            ui->addHorizontalSlider("vol", &L.vol, 1.0f, 0.0f, 1.0f, 0.001f);
            ui->addCheckButton("sidechainsrc", &L.sidechainSrc);
            ui->addButton("finishreq", &L.finishReq);
            ui->addHorizontalSlider("finishtarget", &L.finishTarget, 0.0f, 0.0f, (float)kMaxLen, 1.0f);
            ui->addHorizontalSlider("latencybias", &L.latencyBias, 0.0f, -(float)kMaxLen, (float)kMaxLen, 1.0f);
            ui->addButton("erase", &L.erase);
            ui->addHorizontalBargraph("level", &L.level, 0.0f, 1.0f);
            ui->addHorizontalBargraph("writeidx", &L.writeIdx, 0.0f, (float)kMaxLen);
            ui->addHorizontalBargraph("wraplen", &L.wrapLen, 0.0f, (float)kMaxLen);
            ui->addHorizontalBargraph("readposdiag2", &L.readPos, 0.0f, (float)kMaxLen);
            ui->addHorizontalBargraph("stateflagsdiag", &L.stateFlags, 0.0f, 15.0f);
            ui->closeBox();
        }
        ui->closeBox();
    }

    [[gnu::noinline]] void compute(int n, const Inputs& in, float* loopSum, float* const* solos);
    void skip(int64_t frames, const Inputs& in);

    int activeLoopers() const { return m_activeLoopers; }
    const PoolTrack& trackOf(int looper) const { return m_loopers[looper].track; }
    int chunksHeld(int looper) const { return m_loopers[looper].track.chunksHeld(); }
    uint64_t droppedWrites() const { return m_droppedWrites; }
    uint64_t wholeSampleRenders() const { return m_wholeSampleRenders; }

private:
    static int tailLimitOf(const Looper& L);
    static void fadeOutAt(PoolTrack& track, int last);
    bool dormant(const Looper& L) const;
    void moveOnWithoutSound(Looper& L, int n, const Inputs& in);
    void anchorRunningTakesToTheirPresses(const Inputs& in);
    bool beginVolumeFade(Looper& L, int n, const Inputs& in);
    void finishVolumeFade(Looper& L, int n, float* solo, float* loopSum);
    struct OwnSound {
        LoopReader reader;
        LoopFilter filter;
        LoopDecay decay;
        LoopDrive drive;
        float echo = 0.0f;
        float room = 0.0f;
        float heldDecay = 1.0f;
        float heldFilter = 0.5f;
        float heldDrive = 0.0f;
        double pace = 1.0;
        bool resting() const { return reader.resting() && filter.resting() && decay.resting() && drive.resting() && echo == 0.0f && room == 0.0f; }
    };

    static constexpr float kFadesBelowHandSpeed = 6.0f;

    struct Hand {
        float glideFrom = 1.0f, glideTo = 1.0f, brakeFrom = 1.0f, brakeTo = 1.0f, loudFrom = 1.0f, loudTo = 1.0f;
        bool active = false;

        void aim(bool punched, float glide, float brake) {
            glideFrom = punched ? glideTo : 1.0f;
            brakeFrom = punched ? brakeTo : 1.0f;
            glideTo = punched ? glide : 1.0f;
            brakeTo = punched ? brake : 1.0f;
            loudFrom = loudTo;
            loudTo = std::min(1.0f, kFadesBelowHandSpeed * brakeTo);
            active = glideFrom != 1.0f || glideTo != 1.0f || brakeFrom != 1.0f || brakeTo != 1.0f;
        }
        bool fades() const { return loudFrom != 1.0f || loudTo != 1.0f; }
        double speedAt(int i, int n, bool baked) const {
            const float along = (float)(i + 1) / (float)n;
            const float glide = baked ? 1.0f : glideFrom + (glideTo - glideFrom) * along;
            return (double)(glide * (brakeFrom + (brakeTo - brakeFrom) * along));
        }
        float loudAt(int i, int n) const { return loudFrom + (loudTo - loudFrom) * ((float)(i + 1) / (float)n); }
    };

    double positionsUnderTheHand(const Looper& L, double* at, int n, double step, double wrapLen) const;
    void quietenTheBrake(float* out, int n) const;

    Hand m_hand;
    GridMark markedAt(double masterPhase) const;
    double phasePerSample() const;
    void runAheadOfTheGrid(double frames, const Inputs& in);
    uint32_t loopsWithEffects(const VolumeEffects& effects) const;
    uint32_t loopsWithTheirOwnSound(const LoopStrip& strip) const;
    void sleepWithItsEffects(int looper, uint32_t others);
    void prepareOwnSound(const Looper& L, int looper, const Inputs& in);
    void applyOwnSound(const Looper& L, int looper, const Inputs& in, float* solo, int n);
    static void feed(std::vector<float>& bus, const float* x, float& amount, float aim, int n);
    void feedTheSends(int looper, const Inputs& in, int n);
    static const float* tapsOf(const Looper& L, int from, int to, float* gathered);
    bool renderAtSpeed(const Looper& L, double first, double speed, int n, double wrapLen, float gain, float* out);
    bool renderMoved(const Looper& L, double* at, int n, double wrapLen, float gain, float* out);
    bool renderPlain(const Looper& L, double* at, int n, double wrapLen, float gain, float* out);
    bool beginAside(Looper& L, int looper, int n, const Inputs& in, bool shaped, bool ownSound);
    void finishAside(Looper& L, int looper, uint32_t bit, int n, const Inputs& in, float* solo, float* loopSum);
    void applyVolumeEffects(const Looper& L, int looper, const Inputs& in, float* solo, int n);
    void runLooper(Looper& L, int n, const Inputs& in, float* solo, float* loopSum);
    [[gnu::always_inline]] inline bool runSteadyLooper(Looper& L, int n, const Inputs& in, float* solo, float* loopSum);
    bool runPlayingLooper(Looper& L, int n, const Inputs& in, float* solo, float* loopSum);
    bool runRecordingLooper(Looper& L, int n, const Inputs& in, float* solo);
    void finishPlayingBlock(Looper& L, int n, bool silent, const float* out, float* solo, float* loopSum);
    bool renderPositions(const Looper& L, double* at, int n, double wrapLen, float gain, float* out);
    static bool anySounding(const float* out, int n);
    static bool renderClearOfSeam(const float* taps, int from, const double* at, int n, float gain, float* out);
    static void renderAcrossSeam(const Looper& L, double* at, int n, double wrapLen, float gain, float* out);
    float decayedPeak(float peak, const float* out, int n) const;
    float silentPeak(float peak) const;
    void keepPreRoll(const float* in, int n);
    float preRollBefore(int samplesBack) const;

    static_assert(kLoopers == kVolumeEffectLoops);
    Looper m_loopers[kLoopers];
    VolumeShaper m_shapers[kLoopers];
    EffectSpan m_effectSpan[kLoopers] = {};
    uint32_t m_awakeShapers = 0;
    OwnSound m_own[kLoopers];
    uint32_t m_awakeOwn = 0;
    int m_movedLooper = -1;
    int m_searchesLeft = 0;
    bool m_asideOwn = false;
    bool m_asideFades = false;
    bool m_asideShaped = false;
    bool m_heardBefore = false;
    double m_placeBefore = 0.0;
    float m_shapeGain[kMaxBlock] = {};
    double m_masterPhasePrev = 0.0;
    float m_effSpeed = 1.0f;
    float m_manualSpeed = 1.0f;
    float m_masterLen = 0.0f;
    GridMark m_grid{ 1, 0, 0 };
    double m_phaseAtTop = 0.0;
    int64_t m_turnsAtTop = 0;
    signed char m_turns[kMaxBlock];
    bool m_anyTurn = false;
    int m_activeLoopers = 0;
    uint64_t m_droppedWrites = 0;
    uint64_t m_wholeSampleRenders = 0;
    float m_levelDecay = 0.0f;
    int m_levelDecayN = -1;
    float m_levelDecayPow = 0.0f;
    float m_levelWeights[kMaxBlock] = {};
    float m_blockOut[kMaxBlock] = {};
    float m_fadeAlone[kMaxBlock] = {};
    float m_fadeAim = 1.0f;
    float m_fadePeakBefore = 0.0f;
    float m_preRoll[kArmLeadSamples] = {};
    int m_preRollEnd = 0;
};

}

#endif
