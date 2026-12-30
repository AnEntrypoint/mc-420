#include "loop_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aloop {

namespace {

inline double wrapAbs(double p, double len) {
    if (p >= 0.0 && p < len) return p + 0.0;
    if (p >= len && p < len + len) return p - len;
    if (p < 0.0 && p >= -len) return p + len;
    return p - std::floor(p / len) * len;
}

inline uint32_t floatBits(float x) {
    uint32_t b;
    std::memcpy(&b, &x, sizeof b);
    return b;
}

inline float bitsFloat(uint32_t b) {
    float x;
    std::memcpy(&x, &b, sizeof x);
    return x;
}

inline double clampd(double x, double lo, double hi) {
    return x < lo ? lo : (x > hi ? hi : x);
}

inline double anchorGridBeatsFor(double takeLenBeats) {
    constexpr double eps = 0.01;
    if (takeLenBeats > 16.0 + eps) return 16.0;
    if (takeLenBeats > 8.0 + eps) return 8.0;
    if (takeLenBeats > 4.0 + eps) return 4.0;
    if (takeLenBeats > 2.0 + eps) return 2.0;
    if (takeLenBeats > 1.0 + eps) return 1.0;
    if (takeLenBeats > 0.5 + eps) return 0.5;
    if (takeLenBeats > 0.25 + eps) return 0.25;
    return 0.125;
}

inline float catmullRom(float fr, float ym1, float y0, float y1, float y2) {
    return y0 + 0.5f * fr * ((y1 - ym1)
                           + fr * ((2.0f * ym1 - 5.0f * y0 + 4.0f * y1 - y2)
                                 + fr * (3.0f * (y0 - y1) + y2 - ym1)));
}

}

LoopEngine::LoopEngine(SamplePool* pool) {
    for (int i = 0; i < kLoopers; i++) m_loopers[i].track.reserve(pool, kMaxLen);
    m_levelDecay = (float)std::pow(0.001, 1.0 / 4096.0);
}

float LoopEngine::decayedPeak(float peak, const float* out, int n) const {
    uint32_t scaledBits[kMaxBlock];
    for (int i = 0; i < n; i++) scaledBits[i] = floatBits(std::fabs(out[i]) * m_levelWeights[i]);
    uint32_t best = floatBits(peak * m_levelDecayPow);
    for (int i = 0; i < n; i++) best = scaledBits[i] > best ? scaledBits[i] : best;
    return bitsFloat(best);
}

float LoopEngine::silentPeak(float peak) const {
    if (peak == 0.0f) return 0.0f;
    const float decayed = peak * m_levelDecayPow;
    return decayed < 1e-30f ? 0.0f : decayed;
}

bool LoopEngine::dormant(const Looper& L) const {
    return L.track.empty() && L.gate < 0.5 && L.rec < 0.5f && L.recPrev < 0.5f;
}

int LoopEngine::tailLimitOf(const Looper& L) {
    return std::min((int)std::max(1.0, L.wlen) + kSeam + 3, kMaxLen - 1);
}

LoopEngine::TakeState LoopEngine::takeState(int looper) const {
    const Looper& L = m_loopers[looper];
    const bool finishing = L.fin != 0.0 || L.finishReq > 0.5f;
    if (L.gate > 0.5 || L.rec > 0.5f) return finishing ? TakeState::Settling : TakeState::Recording;
    if (L.erase >= 0.5f) return TakeState::Empty;
    if (L.track.empty()) return L.finished ? TakeState::Settled : TakeState::Empty;
    return L.tailEnd >= 0 && L.tailEnd < tailLimitOf(L) ? TakeState::Settling : TakeState::Settled;
}

void LoopEngine::describeTake(int looper, double masterPhase, StoredTake& out) const {
    const Looper& L = m_loopers[looper];
    out.mark = markedAt(masterPhase);
    out.serial = L.takeSerial;
    out.tailEnd = L.tailEnd;
    out.wlen = std::max(1.0, L.wlen);
    out.rsm = L.rsm;
    out.coff = L.coff;
    out.rposAtTop = wrapAbs(L.rpos - masterPhase * L.s * L.v, out.wlen);
    out.s = L.s;
    out.v = L.v;
    out.latencyBias = L.latencyBias;
    out.stillWithoutItsEnd = -1;
}

bool LoopEngine::writesItsTail(int looper) const {
    const Looper& L = m_loopers[looper];
    return L.gate <= 0.5 && L.rec <= 0.5f && !L.track.empty() && L.tailEnd >= 0 && L.tailEnd < tailLimitOf(L);
}

bool LoopEngine::describeRunningTake(int looper, double length, double masterPhase, StoredTake& out) const {
    const Looper& L = m_loopers[looper];
    if (L.act <= 0.5 || L.gate <= 0.5) return false;
    const double manualSafe = std::max(0.1, std::fabs((double)m_manualSpeed));
    out.mark = markedAt(masterPhase);
    out.mark.ahead = 0.0;
    out.serial = L.takeSerial;
    out.wlen = std::max(1.0, length);
    out.s = m_masterLen < 0.5f ? 1.0 : 1.0 / clampd((double)m_effSpeed / manualSafe, 0.1, 8.0);
    out.v = L.fold > 0.5 ? 1.0 : L.fin != 0.0 ? L.v : manualSafe;
    out.rsm = L.rsm;
    out.coff = wrapAbs(out.s * L.coff, out.wlen);
    out.rposAtTop = wrapAbs(out.s * (masterPhase - L.rsm) + out.coff - masterPhase * out.s * out.v, out.wlen);
    out.latencyBias = L.latencyBias;
    out.tailEnd = std::max(L.widx, std::min((int)out.wlen + kSeam + 3, kMaxLen - 1));
    out.stillWithoutItsEnd = L.widx;
    return true;
}

void LoopEngine::fadeOutAt(PoolTrack& track, int last) {
    for (int k = 0; k < kSeam && k <= last; k++) track.write(last - k, track.read(last - k) * (float)k / (float)kSeam);
}

bool LoopEngine::shareTake(int looper, StoredTake& out) const {
    const Looper& L = m_loopers[looper];
    if (L.takeSerial != out.serial || !holdsTake(looper)) return false;
    out.track.shareFrom(L.track);
    out.silent = L.track.empty();
    return true;
}

bool LoopEngine::silent() const {
    for (const Looper& L : m_loopers) if (L.gate > 0.5 || (L.audible != 0.0 && !L.track.empty())) return false;
    return true;
}

LoopEngine::GridMark LoopEngine::markedAt(double masterPhase) const {
    GridMark mark = m_grid;
    mark.phase = masterPhase;
    mark.masterLen = m_masterLen;
    return mark;
}

double LoopEngine::phasePerSample() const { return (double)m_effSpeed / std::max(0.1, std::fabs((double)m_manualSpeed)); }

void LoopEngine::runAheadOfTheGrid(double frames, const Inputs& in) {
    const double manualSafe = std::max(0.1, std::fabs((double)in.manualSpeed));
    if (manualSafe == 1.0) m_grid.ahead = 0.0;
    else m_grid.ahead += frames * (double)in.effSpeed * (1.0 - 1.0 / manualSafe);
}

void LoopEngine::catchUpWithTheGrid(int looper, double masterPhase, StoredTake& take) const {
    if (take.v == 1.0) take.rposAtTop += take.s * (m_grid.ahead - take.mark.ahead);
    take.mark.ahead = m_grid.ahead;
    if (firstLoopWasAway(take)) {
        const double length = (double)take.mark.masterLen, passed = m_grid.run + phasePerSample() - take.mark.run;
        const double missed = std::max(0.0, std::round((passed - (masterPhase - take.mark.phase)) / length)) * length;
        take.coff = wrapAbs(take.coff + take.s * missed, take.wlen);
        take.rposAtTop += take.s * take.v * missed;
        take.mark = markedAt(masterPhase);
        return;
    }
    if (take.mark.firstLoop != m_grid.firstLoop || m_masterLen < 0.5f) return;
    const bool topMissed = take.mark.tops != m_grid.tops;
    const double missed = (double)(m_grid.turns - (topMissed ? m_turnsAtTop : take.mark.turns)) * (double)m_masterLen;
    if (topMissed) {
        take.coff = take.s * (take.rsm - m_phaseAtTop);
        take.rposAtTop = (take.stillWithoutItsEnd < 0 ? m_loopers[looper].latencyBias : 0.0) - take.s * take.v * m_phaseAtTop;
    }
    const double turnsInThisBlock = m_masterPhasePrev - masterPhase > 0.5 * (double)m_masterLen ? (double)m_masterLen : 0.0;
    take.coff = wrapAbs(take.coff + take.s * missed, take.wlen);
    take.rposAtTop += take.s * take.v * (missed + turnsInThisBlock);
    take.mark = m_grid;
}

void LoopEngine::adoptTake(int looper, StoredTake& take) {
    Looper& L = m_loopers[looper];
    L.track.swap(take.track);
    L.takeSerial++;
    L.finished = take.silent || !L.track.empty();
    L.tailEnd = take.tailEnd;
    L.wlen = take.wlen;
    L.rsm = take.rsm;
    L.coff = take.coff;
    L.rpos = wrapAbs(take.rposAtTop - take.s * take.v, take.wlen);
    L.s = take.s;
    L.v = take.v;
    L.widx = (int)take.wlen;
    L.fin = L.act = L.gate = L.audible = L.fold = 0.0;
    if (take.stillWithoutItsEnd < 0) return;
    L.rpos = wrapAbs(L.rpos + L.latencyBias, L.wlen);
    if (take.stillWithoutItsEnd < tailLimitOf(L)) fadeOutAt(L.track, take.stillWithoutItsEnd);
}

void LoopEngine::leadArm(int looper, int samplesBeforeBlock, double masterPhasePerSample) {
    if (looper < 0 || looper >= kLoopers) return;
    Looper& L = m_loopers[looper];
    L.armLead = std::clamp(samplesBeforeBlock, -(kMaxBlock - 1), kArmLeadSamples);
    L.armLeadPhasePerSample = masterPhasePerSample;
}

void LoopEngine::startEveryLoopAtTheTop(const Top& top) {
    for (Looper& L : m_loopers) {
        const bool takeRuns = L.gate > 0.5 || L.rec > 0.5f || L.recPrev >= 0.5f;
        if (takeRuns) {
            L.coff += top.phaseBefore - top.phaseNow;
            continue;
        }
        if (L.track.empty() && !L.finished) continue;
        const double wrapLen = std::max(1.0, L.wlen);
        L.coff = wrapAbs(L.s * (L.rsm - top.phaseAtTop), wrapLen);
        L.rpos = wrapAbs(L.latencyBias + L.s * (top.phaseNow - top.phaseAtTop), wrapLen);
    }
    m_masterPhasePrev = top.phaseNow;
    m_phaseAtTop = top.phaseAtTop;
    m_turnsAtTop = m_grid.turns;
    m_grid.tops++;
}

void LoopEngine::keepPreRoll(const float* in, int n) {
    for (int i = 0; i < n; i++) {
        m_preRoll[m_preRollEnd] = in ? in[i] : 0.0f;
        m_preRollEnd = m_preRollEnd + 1 == kArmLeadSamples ? 0 : m_preRollEnd + 1;
    }
}

float LoopEngine::preRollBefore(int samplesBack) const {
    const int at = m_preRollEnd - samplesBack;
    return m_preRoll[at < 0 ? at + kArmLeadSamples : at];
}

void LoopEngine::compute(int n, const Inputs& in, float* loopSum, float* const* solos) {
    if (n > kMaxBlock) n = kMaxBlock;
    const double halfMaster = (double)in.masterLen * 0.5;
    double prev = m_masterPhasePrev;
    int turned = 0;
    for (int i = 0; i < n; i++) {
        const double p = in.masterPhase[i];
        const double step = p - prev;
        m_turns[i] = (signed char)((step < -halfMaster ? 1 : 0) - (step > halfMaster ? 1 : 0));
        turned |= m_turns[i];
        prev = p;
    }
    m_anyTurn = turned != 0;
    m_masterPhasePrev = prev;
    m_effSpeed = in.effSpeed;
    m_manualSpeed = in.manualSpeed;
    if (m_masterLen < 0.5f && in.masterLen >= 0.5f) anchorRunningTakesToTheirPresses(in);
    const double punch = std::max(0.1, std::fabs((double)in.manualSpeed));
    const bool punched = punch != 1.0;
    m_hand.aim(punched, punched && in.glide > 0.0f ? (float)std::pow(punch, -clampd(in.glide, 0.0, 1.0)) : 1.0f, 1.0f - (float)clampd(in.brake, 0.0, 1.0));
    if (m_masterLen != in.masterLen) m_grid.firstLoop++;
    m_masterLen = in.masterLen;
    if (m_anyTurn) for (int i = 0; i < n; i++) m_grid.turns += m_turns[i];
    m_grid.run += (double)n * phasePerSample();
    runAheadOfTheGrid(n, in);
    if (m_levelDecayN != n) {
        m_levelDecayN = n;
        m_levelDecayPow = (float)std::pow((double)m_levelDecay, (double)n);
        for (int i = 0; i < n; i++) m_levelWeights[i] = (float)std::pow((double)m_levelDecay, (double)(n - 1 - i));
    }

    std::memset(loopSum, 0, sizeof(float) * (size_t)n);
    int active = 0;
    const uint32_t shapedLoops = in.effects ? loopsWithEffects(*in.effects) : 0u;
    const uint32_t ownLoops = in.strip ? loopsWithTheirOwnSound(*in.strip) : 0u, besideLoops = shapedLoops | ownLoops;
    m_searchesLeft = kSearchesPerBlock;
    if (in.sends) in.sends->begin(n);
    for (int lp = 0; lp < kLoopers; lp++) {
        Looper& L = m_loopers[lp];
        float* solo = solos ? solos[lp] : nullptr;
        if (dormant(L)) {
            if (std::max(in.clearAll, L.erase) >= 0.5f) L.finished = false;
            if (L.finishReq > 0.5f) L.fin = 1.0;
            L.recPrev = L.rec;
            L.levelPeak *= m_levelDecayPow;
            if (L.levelPeak < 1e-30f) L.levelPeak = 0.0f;
            L.level = L.levelPeak;
            L.stateFlags = (float)(L.fin * 2.0 + L.act * 4.0 + L.gate * 8.0);
            L.wrapLen = (float)std::max(1.0, L.wlen);
            L.writeIdx = (float)L.widx;
            if (L.finished) moveOnWithoutSound(L, n, in);
            L.readPos = (float)L.rpos;
            if (solo && !L.soloSilent) std::memset(solo, 0, sizeof(float) * (size_t)n);
            L.soloSilent = true;
            L.armLead = 0;
            if (besideLoops >> lp & 1u) sleepWithItsEffects(lp, ~(1u << lp));
            continue;
        }
        active++;
        const bool aside = ((double)L.vol != L.volHeard || (besideLoops >> lp & 1u)) && beginAside(L, lp, n, in, (shapedLoops >> lp & 1u) != 0u, (ownLoops >> lp & 1u) != 0u);
        float* const mixedInto = aside ? m_fadeAlone : loopSum;
        if (!runSteadyLooper(L, n, in, solo, mixedInto) && !runPlayingLooper(L, n, in, solo, mixedInto) && !runRecordingLooper(L, n, in, solo))
            runLooper(L, n, in, solo, mixedInto);
        if (aside) finishAside(L, lp, 1u << lp, n, in, solo, loopSum);
        L.armLead = 0;
    }
    m_activeLoopers = active;
    keepPreRoll(in.prevFiltIn, n);
}

void LoopEngine::anchorRunningTakesToTheirPresses(const Inputs& in) {
    const auto strayed = [&](const Looper& L) { return L.gate > 0.5 && L.armedOnGrid != in.masterLen; };
    const Looper* first = nullptr;
    if (in.masterLooper >= 0 && in.masterLooper < kLoopers && strayed(m_loopers[in.masterLooper])) first = &m_loopers[in.masterLooper];
    const double rate = phasePerSample(), length = (double)in.masterLen;
    const double passed = first ? std::round(((double)(first->widx + 1) * rate - in.masterPhase[0]) / length) * length : 0.0;
    for (Looper& L : m_loopers) {
        if (!strayed(L)) continue;
        if (&L == first) L.rsm = 0.0;
        else if (first) L.rsm = (double)(first->widx - L.widx) * rate - passed;
        else L.rsm = in.masterPhase[0] - (double)(L.widx + 1) * rate;
        L.coff = -(double)m_turns[0] * length;
    }
}

[[gnu::noinline]] void LoopEngine::moveOnWithoutSound(Looper& L, int n, const Inputs& in) {
    const double wrapLen = std::max(1.0, L.wlen);
    if (m_anyTurn) {
        int turns = 0;
        for (int i = 0; i < n; i++) turns += m_turns[i];
        L.coff = wrapAbs(L.coff + turns * (in.masterLen < 0.5f ? wrapLen : L.s * (double)in.masterLen), wrapLen);
    }
    const double manualSafe = std::max(0.1, std::fabs((double)in.manualSpeed));
    const auto due = [&](int i) { return wrapAbs(L.s * (in.masterPhase[i] - L.rsm) + L.latencyBias + L.coff, wrapLen); };
    if (manualSafe == 1.0 && L.v == 1.0 && !m_hand.active) {
        L.rpos = due(n - 1);
        return;
    }
    const double hand = m_hand.active ? m_hand.speedAt(n / 2, n, L.v != 1.0) : 1.0;
    const double step = clampd(in.effSpeed, 0.1, 8.0) * L.s * (L.v != 1.0 ? L.v / manualSafe : 1.0) * hand;
    const bool drawnToTheGrid = L.v == 1.0 && std::fabs((double)in.effSpeed - 1.0) <= 0.3 && !m_hand.active;
    if (!drawnToTheGrid) {
        L.rpos = wrapAbs(L.rpos + (double)n * step, wrapLen);
        return;
    }
    const double half = wrapLen * 0.5;
    for (int i = 0; i < n; i++) L.rpos = wrapAbs(L.rpos + step + (wrapAbs(due(i) - L.rpos + half, wrapLen) - half) * 0.0005, wrapLen);
}

[[gnu::noinline]] double LoopEngine::positionsUnderTheHand(const Looper& L, double* at, int n, double step, double wrapLen) const {
    double rpos = L.rpos;
    for (int i = 0; i < n; i++) {
        rpos = wrapAbs(rpos + step * m_hand.speedAt(i, n, L.v != 1.0), wrapLen);
        at[i] = rpos;
    }
    return rpos;
}

[[gnu::noinline]] void LoopEngine::quietenTheBrake(float* out, int n) const {
    for (int i = 0; i < n; i++) out[i] *= m_hand.loudAt(i, n);
}

[[gnu::noinline]] bool LoopEngine::beginVolumeFade(Looper& L, int n, const Inputs& in) {
    if (L.audible == 0.0 || L.track.empty()) {
        L.volHeard = (double)L.vol;
        L.volFadeLeft = 0;
        return false;
    }
    const bool fallsSilentAnyway = L.play < 0.5f || L.erase >= 0.5f || in.clearAll >= 0.5f;
    if (fallsSilentAnyway) {
        L.volStep = 0.0;
        L.volFadeLeft = 0;
    } else if (L.volFadeLeft == 0 || L.volAim != L.vol) {
        L.volAim = L.vol;
        L.volStep = ((double)L.vol - L.volHeard) / (double)kSeam;
        L.volFadeLeft = kSeam;
    }
    m_fadeAim = L.vol;
    m_fadePeakBefore = L.levelPeak;
    L.vol = 1.0f;
    std::memset(m_fadeAlone, 0, sizeof(float) * (size_t)n);
    return true;
}

uint32_t LoopEngine::loopsWithEffects(const VolumeEffects& effects) const {
    uint32_t loops = m_awakeShapers;
    for (int lp = 0; lp < kLoopers; lp++) loops |= (uint32_t)(effects.inUse(lp) != 0u) << lp;
    return loops;
}

uint32_t LoopEngine::loopsWithTheirOwnSound(const LoopStrip& strip) const { return m_awakeOwn | strip.loopsAwayFromRest(); }

[[gnu::noinline]] void LoopEngine::sleepWithItsEffects(int looper, uint32_t others) {
    m_own[looper] = OwnSound();
    m_awakeOwn &= others;
    m_shapers[looper].startWithTheNextSound();
    m_awakeShapers &= others;
}

[[gnu::noinline]] bool LoopEngine::beginAside(Looper& L, int looper, int n, const Inputs& in, bool shaped, bool ownSound) {
    m_asideFades = (double)L.vol != L.volHeard && beginVolumeFade(L, n, in);
    m_asideShaped = shaped;
    m_asideOwn = ownSound;
    if (!shaped && !ownSound) return m_asideFades;
    m_placeBefore = L.rpos;
    m_heardBefore = L.audible != 0.0 && L.gate < 0.5;
    const bool fallsAwayAsItWas = std::max(in.clearAll, L.erase) >= 0.5f;
    if (shaped && !fallsAwayAsItWas) m_shapers[looper].take(*in.effects, looper, true);
    if (ownSound) {
        if (!fallsAwayAsItWas) prepareOwnSound(L, looper, in);
        m_movedLooper = m_own[looper].reader.resting() ? -1 : looper;
    }
    if (!m_asideFades) {
        m_fadePeakBefore = L.levelPeak;
        std::memset(m_fadeAlone, 0, sizeof(float) * (size_t)n);
    }
    return true;
}

[[gnu::noinline]] void LoopEngine::finishAside(Looper& L, int looper, uint32_t bit, int n, const Inputs& in, float* solo, float* loopSum) {
    m_movedLooper = -1;
    if (m_asideOwn) applyOwnSound(L, looper, in, solo, n);
    if (m_asideShaped) {
        applyVolumeEffects(L, looper, in, solo, n);
        m_awakeShapers = m_shapers[looper].resting() ? m_awakeShapers & ~bit : m_awakeShapers | bit;
    }
    if (m_asideFades) {
        finishVolumeFade(L, n, solo, loopSum);
    } else {
        for (int i = 0; i < n; i++) loopSum[i] += m_fadeAlone[i];
        L.levelPeak = L.level = decayedPeak(m_fadePeakBefore, m_fadeAlone, n);
    }
    if (!m_asideOwn) return;
    if (in.sends) feedTheSends(looper, in, n);
    m_awakeOwn = m_own[looper].resting() ? m_awakeOwn & ~bit : m_awakeOwn | bit;
}

void LoopEngine::prepareOwnSound(const Looper& L, int looper, const Inputs& in) {
    OwnSound& own = m_own[looper];
    const double wrapLen = std::max(1.0, L.wlen);
    const double sixteenth = in.masterLen < 0.5f ? wrapLen / kSixteenthsOfALoopWithoutAGrid : (double)in.masterLen * L.s / (kSixteenthsOfABeat * std::max(1.0, (double)in.recordedBeats));
    const double shift = LoopReader::shiftOf(in.strip->now(looper, LoopValue::Start), wrapLen, sixteenth);
    const double ratio = LoopReader::ratioOf(in.strip->now(looper, LoopValue::Pitch));
    if (!m_heardBefore) {
        own.reader.standAtOnce(shift, ratio);
        own.decay.strike();
        return;
    }
    own.reader.aim(shift, ratio, L.rpos, wrapLen, m_searchesLeft, [&L, wrapLen](int first, int count, float* out) {
        const int length = std::max(1, (int)wrapLen);
        int at = first % length;
        if (at < 0) at += length;
        for (int done = 0; done < count; at = 0) {
            const int run = std::min(count - done, length - at);
            L.track.copyRange(at, run, out + done);
            done += run;
        }
    });
}

void LoopEngine::applyOwnSound(const Looper& L, int looper, const Inputs& in, float* solo, int n) {
    OwnSound& own = m_own[looper];
    const bool passedItsTop = L.rpos < m_placeBefore, wiping = std::max(in.clearAll, L.erase) >= 0.5f;
    if (passedItsTop && !wiping) own.decay.strike();
    if (!wiping) {
        own.heldDecay = clamp01(in.strip->now(looper, LoopValue::Decay));
        own.heldFilter = in.strip->now(looper, LoopValue::Filter);
        own.heldDrive = clamp01(in.strip->now(looper, LoopValue::Drive));
    }
    const float decay = own.heldDecay, filter = own.heldFilter, drive = own.heldDrive;
    if (decay != 1.0f || !own.decay.resting()) own.decay.process(decay, m_fadeAlone, n);
    if (drive != 0.0f || !own.drive.resting()) {
        const float level = L.vol * (1.0f - in.sidechainEnv * (1.0f - L.sidechainSrc));
        own.drive.process(drive, level, m_fadeAlone, n);
    }
    if (!WholeMixFilter::open(filter) || !own.filter.resting()) own.filter.process(filter, m_fadeAlone, n);
    const bool lastBlockBeforeItIsGone = L.track.empty() && L.gate < 0.5;
    if (lastBlockBeforeItIsGone) for (int i = 0; i < n; i++) m_fadeAlone[i] *= (float)(n - 1 - i) / (float)n;
    if (solo && !L.soloSilent) std::copy(m_fadeAlone, m_fadeAlone + n, solo);
}

void LoopEngine::feed(std::vector<float>& bus, const float* x, float& amount, float aim, int n) {
    const float moved = aim + (amount - aim) * std::exp(-(float)n / 240.0f), to = std::fabs(moved - aim) < 1.0e-4f ? aim : moved;
    const float step = (to - amount) / (float)n;
    for (int i = 0; i < n; i++) bus[(size_t)i] += x[i] * (amount + step * (float)(i + 1));
    amount = to;
}

void LoopEngine::feedTheSends(int looper, const Inputs& in, int n) {
    OwnSound& own = m_own[looper];
    LoopSends& sends = *in.sends;
    const bool wiping = std::max(in.clearAll, m_loopers[looper].erase) >= 0.5f;
    const float echo = wiping ? own.echo : clamp01(in.strip->now(looper, LoopValue::Delay)), room = wiping ? own.room : clamp01(in.strip->now(looper, LoopValue::Reverb));
    if (echo != 0.0f || own.echo != 0.0f) {
        feed(sends.echo, m_fadeAlone, own.echo, echo, n);
        sends.mostEcho = std::max(sends.mostEcho, own.echo);
        sends.echoFed = true;
    }
    if (room != 0.0f || own.room != 0.0f) {
        feed(sends.room, m_fadeAlone, own.room, room, n);
        sends.mostRoom = std::max(sends.mostRoom, own.room);
        sends.roomFed = true;
    }
}

bool LoopEngine::renderPositions(const Looper& L, double* at, int n, double wrapLen, float gain, float* out) {
    return m_movedLooper < 0 ? renderPlain(L, at, n, wrapLen, gain, out) : renderMoved(L, at, n, wrapLen, gain, out);
}

const float* LoopEngine::tapsOf(const Looper& L, int from, int to, float* gathered) {
    if (((from ^ to) >> SamplePool::kChunkShift) == 0) {
        const float* chunk = L.track.chunkAt(from >> SamplePool::kChunkShift);
        return chunk ? chunk + (from & SamplePool::kChunkMask) : nullptr;
    }
    L.track.copyRange(from, to - from + 1, gathered);
    return gathered;
}

bool LoopEngine::renderAtSpeed(const Looper& L, double first, double speed, int n, double wrapLen, float gain, float* out) {
    const double last = first + speed * (double)(n - 1);
    const int from = (int)first - 1, to = (int)last + 3;
    const bool clearOfSeam = first >= (double)kSeam && last + 4.0 < wrapLen && last + 4.0 < (double)kMaxLen;
    if (!clearOfSeam || to - from + 1 > kGatherTaps) {
        double at[kSteadyBlock];
        for (int i = 0; i < n; i++) at[i] = first + speed * (double)i;
        return renderPlain(L, at, n, wrapLen, gain, out);
    }
    float gathered[kGatherTaps];
    const float* taps = tapsOf(L, from, to, gathered);
    if (!taps) return false;
    constexpr double kOne = 4294967296.0;
    uint64_t at = (uint64_t)((first - (double)(from + 1)) * kOne);
    const uint64_t step = (uint64_t)(speed * kOne);
    const auto between = [](uint64_t place) { return (float)(int32_t)((uint32_t)place >> 1) * (1.0f / 2147483648.0f); };
    int i = 0;
    for (; i + 4 <= n; i += 4, at += 4 * step) {
        const uint64_t b = at + step, c = b + step, d = c + step;
        const FourTaps t = crosswise(taps + (at >> 32), taps + (b >> 32), taps + (c >> 32), taps + (d >> 32));
        const FourFloats part = { between(at), between(b), between(c), between(d) };
        const FourFloats y = (t.here + 0.5f * part * ((t.after - t.before)
                                + part * ((2.0f * t.before - 5.0f * t.here + 4.0f * t.after - t.beyond)
                                + part * (3.0f * (t.here - t.after) + t.beyond - t.before)))) * gain;
        std::memcpy(out + i, &y, sizeof y);
    }
    for (; i < n; i++, at += step) {
        const float* t = taps + (at >> 32);
        out[i] = catmullRom(between(at), t[0], t[1], t[2], t[3]) * gain;
    }
    return anySounding(out, n);
}

[[gnu::noinline]] bool LoopEngine::renderMoved(const Looper& L, double* at, int n, double wrapLen, float gain, float* out) {
    OwnSound& own = m_own[m_movedLooper];
    const double pace = n > 1 ? (at[n - 1] - at[0]) / (double)(n - 1) : 0.0;
    const bool runsStraight = pace > 0.0 && pace < 16.0;
    if (runsStraight) own.pace = pace;
    const LoopReader::Heads heads = own.reader.advance(n, own.pace);
    const auto renderHead = [&](double offset, double perStep, float* into) {
        const bool betweenSamples = perStep != 0.0;
        double moved[kSteadyBlock];
        const double lap = std::floor((at[0] + offset + perStep) / wrapLen) * wrapLen;
        if (betweenSamples && runsStraight) return renderAtSpeed(L, at[0] + offset + perStep - lap, pace + perStep, n, wrapLen, gain, into);
        for (int i = 0; i < n; i++) moved[i] = at[i] + offset + perStep * (double)(i + 1) - lap;
        return renderPlain(L, moved, n, wrapLen, gain, into);
    };
    bool sounds = renderHead(heads.now, heads.perStep, out);
    if (heads.two) {
        float before[kSteadyBlock];
        if (!renderHead(heads.before, heads.perStepBefore, before)) std::memset(before, 0, sizeof before);
        if (!sounds) std::memset(out, 0, sizeof(float) * (size_t)n);
        for (int i = 0; i < n; i++) {
            const float share = std::min(1.0f, heads.share + heads.shareStep * (float)(i + 1)), eased = share * share * (3.0f - 2.0f * share);
            out[i] = before[i] + (out[i] - before[i]) * eased;
        }
        sounds = anySounding(out, n);
    }
    at[n - 1] = wrapAbs(at[n - 1], wrapLen);
    return sounds;
}

void LoopEngine::applyVolumeEffects(const Looper& L, int looper, const Inputs& in, float* solo, int n) {
    const bool heardNow = L.audible != 0.0 && L.gate < 0.5;
    if (!m_heardBefore && !heardNow) {
        m_shapers[looper].startWithTheNextSound();
        return;
    }
    EffectSpan& span = m_effectSpan[looper];
    if (std::max(in.clearAll, L.erase) >= 0.5f) {
        const double moved = span.to - span.from;
        span.from = span.to;
        span.to += moved;
    } else {
        const double perPhase = std::max(0.1, L.s);
        const double advance = SongBeat::advanceBetween(m_placeBefore, L.rpos, std::max(1.0, L.wlen), (double)n * perPhase, n) / perPhase;
        const double beatLen = in.masterLen < 0.5f ? std::max(1.0, L.wlen) / kBeatsOfALoopWithoutAGrid : (double)in.masterLen / std::max(1.0, (double)in.recordedBeats);
        span = SongBeat{ (double)in.masterLen, beatLen }.spanEndingAt(L.rsm + (L.rpos - (double)L.latencyBias) / perPhase, advance);
    }
    m_shapers[looper].levels(span, m_shapeGain, n);
    for (int i = 0; i < n; i++) m_fadeAlone[i] *= m_shapeGain[i];
    if (solo && !L.soloSilent) for (int i = 0; i < n; i++) solo[i] *= m_shapeGain[i];
}

[[gnu::noinline]] void LoopEngine::finishVolumeFade(Looper& L, int n, float* solo, float* loopSum) {
    const bool stands = L.volFadeLeft == 0;
    L.vol = m_fadeAim;
    for (int i = 0; i < n; i++) {
        const double gain = stands || i + 1 < L.volFadeLeft ? L.volHeard + L.volStep * (double)(i + 1) : (double)m_fadeAim;
        m_fadeAlone[i] = (float)((double)m_fadeAlone[i] * gain);
        if (solo) solo[i] = (float)((double)solo[i] * gain);
        loopSum[i] += m_fadeAlone[i];
    }
    L.levelPeak = L.level = decayedPeak(m_fadePeakBefore, m_fadeAlone, n);
    if (stands) return;
    L.volFadeLeft = std::max(0, L.volFadeLeft - n);
    L.volHeard = L.volFadeLeft ? L.volHeard + L.volStep * (double)n : (double)m_fadeAim;
}

void LoopEngine::skip(int64_t frames, const Inputs& in) {
    if (frames <= 0) return;
    keepPreRoll(nullptr, (int)std::min<int64_t>(frames, kArmLeadSamples));
    const double masterLen = in.masterLen;
    const double manualSafe = std::max(0.1, std::fabs((double)in.manualSpeed));
    double turns = 0.0;
    if (masterLen >= 0.5) {
        const double position = m_masterPhasePrev + (double)frames * (double)in.effSpeed / manualSafe;
        turns = std::floor(position / masterLen);
        m_masterPhasePrev = position - turns * masterLen;
        m_grid.turns += (int64_t)turns;
    }
    m_grid.run += (double)frames * (double)in.effSpeed / manualSafe;
    runAheadOfTheGrid((double)frames, in);
    for (Looper& L : m_loopers) {
        if (dormant(L) && !L.finished) continue;
        if (L.gate > 0.5) {
            L.widx = (int)std::min<int64_t>(L.widx + frames, kMaxLen - 1);
            L.coff += turns * masterLen;
            continue;
        }
        const double wrapLen = std::max(1.0, L.wlen);
        const double speedForTake = L.v != 1.0 ? L.v / manualSafe : 1.0;
        L.coff = wrapAbs(L.coff + turns * L.s * masterLen, wrapLen);
        L.rpos = wrapAbs(L.rpos + (double)frames * clampd(in.effSpeed, 0.1, 8.0) * L.s * speedForTake, wrapLen);
        L.audible = 0.0;
    }
}

bool LoopEngine::runSteadyLooper(Looper& L, int n, const Inputs& in, float* solo, float* loopSum) {
    if (n > kSteadyBlock || m_anyTurn || L.rec > 0.5f || L.recPrev >= 0.5f || L.gate != 0.0) return false;
    const double wipe = std::max(in.clearAll, L.erase);
    if (wipe >= 0.5 || in.masterLen < 0.5f) return false;
    const double manualSafe = std::max(0.1, std::fabs((double)in.manualSpeed));
    if (manualSafe != 1.0 || L.v != 1.0 || m_hand.fades()) return false;
    const double audible = L.audible;
    if (audible != (double)L.play * (1.0 - wipe)) return false;
    const double fin = L.finishReq > 0.5f ? 1.0 : L.fin;
    const double act = fin != 0.0 ? L.act : 0.0;
    const bool recording = act > 0.5 && !(fin == 1.0 && (double)L.widx >= (double)L.finishTarget);
    const double wrapLen = std::max(1.0, L.wlen);
    const int tailLimit = std::min((int)wrapLen + kSeam + 3, kMaxLen - 1);
    if (recording || L.tailEnd < tailLimit) return false;

    const double s = L.s, rsm = L.rsm, bias = L.latencyBias, coff = L.coff;
    const double levelGain = (double)L.vol * (1.0 - (double)in.sidechainEnv * (1.0 - (double)L.sidechainSrc));
    float out[kSteadyBlock];
    bool silent = true;
    double lastPos;
    if (audible == 0.0 || levelGain == 0.0 || L.track.empty()) {
        lastPos = wrapAbs(s * (in.masterPhase[n - 1] - rsm) + bias + coff, wrapLen);
    } else {
        double at[kSteadyBlock];
        const double firstAt = s * (in.masterPhase[0] - rsm) + bias + coff;
        const double lapStart = std::floor(firstAt / wrapLen) * wrapLen;
        for (int i = 0; i < n; i++) at[i] = s * (in.masterPhase[i] - rsm) + bias + coff - lapStart;
        silent = !renderPositions(L, at, n, wrapLen, (float)(audible * levelGain), out);
        lastPos = at[n - 1];
    }

    L.fin = fin;
    L.act = act;
    L.fold = in.foldNow > 0.5f ? 1.0 : L.fold;
    L.rpos = lastPos;
    L.wrapLen = (float)wrapLen;
    finishPlayingBlock(L, n, silent, out, solo, loopSum);
    return true;
}

bool LoopEngine::runPlayingLooper(Looper& L, int n, const Inputs& in, float* solo, float* loopSum) {
    if (n < 1 || n > kSteadyBlock || m_anyTurn || L.rec > 0.5f || L.gate != 0.0) return false;
    const double wipe = std::max(in.clearAll, L.erase);
    if (wipe >= 0.5) return false;
    const double audible = L.audible;
    if (audible != (double)L.play * (1.0 - wipe)) return false;
    const double fin = L.finishReq > 0.5f ? 1.0 : L.fin;
    const double act = fin != 0.0 ? L.act : 0.0;
    const double gateCur = (act > 0.5 ? 1.0 : 0.0) * (1.0 - fin * ((double)L.widx >= (double)L.finishTarget ? 1.0 : 0.0));
    if (gateCur != 0.0) return false;
    const double wrapLen = std::max(1.0, L.wlen);
    const int tailLimit = std::min((int)wrapLen + kSeam + 3, kMaxLen - 1);
    const bool tailWriting = L.tailEnd >= 0 && L.tailEnd < tailLimit;
    if (tailWriting) return false;
    if (L.tailEnd < 0 && !L.track.empty()) L.track.write(L.widx, 0.0f);

    const double effSpeed = in.effSpeed;
    const double speedClamped = clampd(effSpeed, 0.1, 8.0);
    const double manualSafe = std::max(0.1, std::fabs((double)in.manualSpeed));
    const bool manualPunchActive = std::fabs(effSpeed - 1.0) > 0.3;
    const double s = L.s, v = L.v, rsm = L.rsm, coff = L.coff, latencyBias = L.latencyBias;
    const bool vBaked = v != 1.0;
    const double speedForTake = vBaked ? v / manualSafe : 1.0;
    const bool varispeedActive = manualSafe != 1.0 || vBaked;
    const double resync = (manualPunchActive || vBaked) ? 0.0 : 0.0005;
    const double half = wrapLen * 0.5;

    double at[kSteadyBlock];
    double rpos = L.rpos;
    if (m_hand.active) {
        rpos = positionsUnderTheHand(L, at, n, speedClamped * s * speedForTake, wrapLen);
    } else {
        for (int i = 0; i < n; i++) {
            const double masterPhase = in.masterPhase[i];
            const double absPos = wrapAbs(s * (masterPhase - rsm) + latencyBias + coff, wrapLen);
            if (!varispeedActive) {
                rpos = absPos;
            } else {
                const double delta = wrapAbs(absPos - rpos + half, wrapLen) - half;
                rpos = wrapAbs(rpos + speedClamped * s * speedForTake + delta * resync, wrapLen);
            }
            at[i] = rpos;
        }
    }

    const double levelGain = (double)L.vol * (1.0 - (double)in.sidechainEnv * (1.0 - (double)L.sidechainSrc));
    float out[kSteadyBlock];
    bool silent = true;
    if (audible != 0.0 && levelGain != 0.0 && !L.track.empty())
        silent = !renderPositions(L, at, n, wrapLen, (float)(audible * levelGain), out);
    if (!silent && m_hand.fades()) quietenTheBrake(out, n);

    L.fin = fin;
    L.act = act;
    L.fold = in.foldNow > 0.5f ? 1.0 : L.fold;
    L.rpos = rpos;
    L.wrapLen = (float)wrapLen;
    finishPlayingBlock(L, n, silent, out, solo, loopSum);
    return true;
}

bool LoopEngine::runRecordingLooper(Looper& L, int n, const Inputs& in, float* solo) {
    if (n < 1 || n > kSteadyBlock || m_anyTurn) return false;
    if (in.clearAll != 0.0f || L.erase != 0.0f) return false;
    const bool recHigh = L.rec > 0.5f;
    if (recHigh && L.recPrev < 0.5f) return false;
    const double fin = L.finishReq > 0.5f ? 1.0 : L.fin;
    const double act = (recHigh || fin != 0.0) ? L.act : 0.0;
    if (act <= 0.5) return false;
    const bool stopPressed = fin != 0.0 && L.fin == 0.0;
    if (stopPressed) return false;
    const int widxStart = L.widx;
    if (fin != 0.0 && (double)(widxStart + n - 1) >= (double)L.finishTarget) return false;
    if (widxStart + n >= kMaxLen - 1) return false;

    const double manualSafe = std::max(0.1, std::fabs((double)in.manualSpeed));
    const double wrapLen = std::max(1.0, L.wlen);
    const double s = L.s, v = L.v, rsm = L.rsm, coff = L.coff, latencyBias = L.latencyBias;
    const bool vBaked = v != 1.0;
    const bool varispeedActive = manualSafe != 1.0 || vBaked || m_hand.active;
    double rpos = L.rpos;
    if (!varispeedActive) {
        rpos = wrapAbs(s * (in.masterPhase[n - 1] - rsm) + latencyBias + coff, wrapLen);
    } else {
        const double effSpeed = in.effSpeed;
        const double speedClamped = clampd(effSpeed, 0.1, 8.0);
        const bool manualPunchActive = std::fabs(effSpeed - 1.0) > 0.3;
        const double speedForTake = vBaked ? v / manualSafe : 1.0;
        const double resync = (manualPunchActive || vBaked || m_hand.active) ? 0.0 : 0.0005;
        const double half = wrapLen * 0.5;
        for (int i = 0; i < n; i++) {
            const double absPos = wrapAbs(s * (in.masterPhase[i] - rsm) + latencyBias + coff, wrapLen);
            const double delta = wrapAbs(absPos - rpos + half, wrapLen) - half;
            const double hand = m_hand.active ? m_hand.speedAt(i, n, vBaked) : 1.0;
            rpos = wrapAbs(rpos + speedClamped * s * speedForTake * hand + delta * resync, wrapLen);
        }
    }

    m_droppedWrites += (uint64_t)L.track.writeRange(widxStart + 1, in.prevFiltIn, n);

    const double audibleTarget = (double)L.play;
    double audible = L.audible;
    for (int i = 0; i < n; i++) audible += std::max(-kStopFadeStep, std::min(kStopFadeStep, audibleTarget - audible));

    if (solo && !L.soloSilent) std::memset(solo, 0, sizeof(float) * (size_t)n);
    L.audible = audible;
    L.soloSilent = solo != nullptr;
    L.fin = fin;
    L.act = act;
    L.rpos = rpos;
    L.gate = 1.0;
    L.fold = in.foldNow > 0.5f ? 1.0 : L.fold;
    L.widx = widxStart + n;
    L.recPrev = L.rec;
    L.levelPeak = silentPeak(L.levelPeak);
    L.level = L.levelPeak;
    L.writeIdx = (float)L.widx;
    L.wrapLen = (float)wrapLen;
    L.readPos = (float)rpos;
    L.stateFlags = (float)(fin * 2.0 + act * 4.0 + 8.0);
    return true;
}

void LoopEngine::finishPlayingBlock(Looper& L, int n, bool silent, const float* out, float* solo, float* loopSum) {
    float peak = L.levelPeak;
    if (silent) {
        if (solo && !L.soloSilent) std::memset(solo, 0, sizeof(float) * (size_t)n);
        peak = silentPeak(peak);
    } else {
        for (int i = 0; i < n; i++) loopSum[i] += out[i];
        if (solo) std::memcpy(solo, out, sizeof(float) * (size_t)n);
        peak = decayedPeak(peak, out, n);
    }
    L.recPrev = L.rec;
    L.soloSilent = solo ? silent : false;
    L.levelPeak = peak;
    L.level = peak;
    L.writeIdx = (float)L.widx;
    L.readPos = (float)L.rpos;
    L.stateFlags = (float)(L.fin * 2.0 + L.act * 4.0);
}

bool LoopEngine::renderPlain(const Looper& L, double* at, int n, double wrapLen, float gain, float* out) {
    double lowest = at[0], highest = at[0];
    for (int i = 1; i < n; i++) {
        lowest = at[i] < lowest ? at[i] : lowest;
        highest = at[i] > highest ? at[i] : highest;
    }
    const bool clearOfSeam = lowest >= (double)kSeam && highest + 3.0 < wrapLen && highest + 3.0 < (double)kMaxLen;
    const int from = (int)lowest - 1, to = (int)highest + 2;
    if (clearOfSeam && to - from + 1 <= kGatherTaps) {
        float gathered[kGatherTaps];
        const float* taps = tapsOf(L, from, to, gathered);
        if (!taps) return false;
        if (renderClearOfSeam(taps, from, at, n, gain, out)) m_wholeSampleRenders++;
    } else {
        renderAcrossSeam(L, at, n, wrapLen, gain, out);
    }
    return anySounding(out, n);
}

bool LoopEngine::anySounding(const float* out, int n) {
    int sounding = 0;
    for (int i = 0; i < n; i++) sounding |= out[i] != 0.0f;
    return sounding != 0;
}

bool LoopEngine::renderClearOfSeam(const float* taps, int from, const double* at, int n, float gain, float* out) {
    const int lead = (int)at[0] - 1 - from;
    int base[kSteadyBlock];
    float fraction[kSteadyBlock];
    int scattered = 0;
    uint32_t fractionBits = 0;
    for (int i = 0; i < n; i++) {
        base[i] = (int)at[i] - 1 - from;
        fraction[i] = (float)(at[i] - (double)(int)at[i]);
        scattered |= base[i] ^ (lead + i);
        fractionBits |= floatBits(fraction[i]);
    }
    if (scattered) {
        for (int i = 0; i < n; i++) {
            const float* t = taps + base[i];
            out[i] = catmullRom(fraction[i], t[0], t[1], t[2], t[3]) * gain;
        }
        return false;
    }
    const float* t = taps + lead;
    if (fractionBits == 0) {
        for (int i = 0; i < n; i++) out[i] = t[i + 1] * gain;
        return true;
    }
    for (int i = 0; i < n; i++)
        out[i] = catmullRom(fraction[i], t[i], t[i + 1], t[i + 2], t[i + 3]) * gain;
    return false;
}

void LoopEngine::renderAcrossSeam(const Looper& L, double* at, int n, double wrapLen, float gain, float* out) {
    const bool tailReady = L.tailEnd >= (int)wrapLen + kSeam + 3;
    for (int i = 0; i < n; i++) {
        const double pos = at[i] < 0.0 || at[i] >= wrapLen ? wrapAbs(at[i], wrapLen) : at[i];
        at[i] = pos;
        const int base = (int)pos;
        float tap[4];
        if (base >= 1 && ((double)(base + 2) < wrapLen || tailReady) && base + 2 < kMaxLen) {
            L.track.read4(base - 1, tap);
        } else {
            for (int k = 0; k < 4; k++)
                tap[k] = L.track.read((int)wrapAbs((double)(base - 1 + k), wrapLen) % kMaxLen);
        }
        float d = catmullRom((float)(pos - std::floor(pos)), tap[0], tap[1], tap[2], tap[3]);
        if (tailReady && pos < (double)kSeam) {
            const double past = wrapLen + pos;
            L.track.read4((int)past - 1, tap);
            const float continuation = catmullRom((float)(past - std::floor(past)), tap[0], tap[1], tap[2], tap[3]);
            d = continuation + (float)(pos / (double)kSeam) * (d - continuation);
        }
        out[i] = d * gain;
    }
}

void LoopEngine::runLooper(Looper& L, int n, const Inputs& in, float* solo, float* loopSum) {
    const double masterLen = in.masterLen;
    const double wipe = std::max(in.clearAll, L.erase);
    const double beatsPerMasterLen = std::max(1.0, (double)in.recordedBeats);
    const double oneBeat = std::max(1.0, masterLen / beatsPerMasterLen);
    const double effSpeed = in.effSpeed;
    const double speedClamped = clampd(effSpeed, 0.1, 8.0);
    const double manualSafe = std::max(0.1, std::fabs((double)in.manualSpeed));
    const double ratioClamped = clampd(effSpeed / manualSafe, 0.1, 8.0);
    const bool manualPunchActive = std::fabs(effSpeed - 1.0) > 0.3;
    const double finishTarget = L.finishTarget;
    const double latencyBias = L.latencyBias;
    const bool recHigh = L.rec > 0.5f;
    const bool finishReqHigh = L.finishReq > 0.5f;
    const double foldNow = in.foldNow;
    const double levelGain = (double)L.vol * (1.0 - (double)in.sidechainEnv * (1.0 - (double)L.sidechainSrc));
    const double audibleTarget = (double)L.play * (1.0 - wipe);
    double audible = L.audible;
    const bool wantRead = (audible != 0.0 || audibleTarget != 0.0) && levelGain != 0.0;
    const double beatLenNow = masterLen < 0.5 ? oneBeat : oneBeat / ratioClamped;

    double fin = L.fin, act = L.act, wlen = L.wlen, rsm = L.rsm, coff = L.coff, rpos = L.rpos;
    double gatePrev = L.gate, s = L.s, v = L.v, fold = L.fold;
    int widx = L.widx;
    int tailEnd = L.tailEnd;
    float recPrev = L.recPrev;
    float peak = L.levelPeak;
    bool soloSilent = true;
    double wrapLenCur = std::max(1.0, wlen);
    double cycleInc = masterLen < 0.5 ? wrapLenCur : s * masterLen;
    bool vBaked = v != 1.0;
    double speedForTake = vBaked ? v / manualSafe : 1.0;
    bool varispeedActive = manualSafe != 1.0 || vBaked || m_hand.active;
    double resync = (manualPunchActive || vBaked || m_hand.active) ? 0.0 : 0.0005;
    int tailLimit = std::min((int)wrapLenCur + kSeam + 3, kMaxLen - 1);
    const int armAt = L.armLead < 0 ? std::min(-L.armLead, n - 1) : 0;
    const int preRoll = std::max(0, L.armLead);

    if (wipe >= 0.5) {
        const bool tailStillWriting = tailEnd >= 0 && tailEnd < tailLimit;
        if (tailStillWriting || audible == 0.0) tailEnd = -1;
        if (audible == 0.0) {
            L.track.clear();
            L.finished = false;
        }
    }

    for (int i = 0; i < n; i++) {
        const double masterPhase = in.masterPhase[i];
        const double turns = (double)m_turns[i];
        const bool armEdge = i >= armAt && recHigh && recPrev < 0.5f;
        if (i >= armAt) recPrev = L.rec;

        if (armEdge) {
            rsm = masterPhase - (double)preRoll * L.armLeadPhasePerSample;
            L.armedOnGrid = in.masterLen;
            L.takeSerial++;
            L.finished = false;
            L.track.clear();
            tailEnd = -1;
            for (int k = 0; k < preRoll; k++)
                if (!L.track.write(k, preRollBefore(preRoll - k) * (float)(1.0 - wipe))) m_droppedWrites++;
        }
        const double finBefore = fin;
        fin = armEdge ? 0.0 : (finishReqHigh ? 1.0 : fin);
        const bool keepAlive = recHigh || fin != 0.0;
        act = armEdge ? 1.0 : (keepAlive ? act : 0.0);
        const bool stopPressed = act > 0.5 && fin != 0.0 && finBefore == 0.0;

        const double gateCur = (act > 0.5 ? 1.0 : 0.0) * (1.0 - fin * ((double)widx >= finishTarget ? 1.0 : 0.0));
        if (armEdge) widx = preRoll;
        else if (gateCur != 0.0) widx = std::min(widx + 1, kMaxLen - 1);

        const bool finishEdge = gateCur < 0.5 && gatePrev > 0.5;
        gatePrev = gateCur;

        if (finishEdge) {
            const double writeIdxForLatch = fin != 0.0 ? finishTarget : (double)widx;
            const double intendedTakeLen = finishTarget > 0.5 ? finishTarget : writeIdxForLatch;
            const double finishTakeLen = std::max(1.0, intendedTakeLen);
            const double takeLenBeats = finishTakeLen / beatLenNow;
            const double anchorGridLenNow = std::max(1.0, std::min(anchorGridBeatsFor(takeLenBeats) * beatLenNow, masterLen));
            const double gridMultiple = std::max(1.0, std::ceil(finishTakeLen / anchorGridLenNow - 0.01));
            double snapped;
            if (finishTarget > 0.5) snapped = finishTakeLen;
            else if (masterLen < 0.5) snapped = finishTakeLen;
            else if (std::fabs(finishTakeLen - masterLen) < 0.5) snapped = finishTakeLen;
            else snapped = gridMultiple * anchorGridLenNow;
            wlen = std::max(1.0, snapped);
            L.finished = true;
        }
        if (armEdge) s = 1.0;
        else if (finishEdge) s = masterLen < 0.5 ? 1.0 : 1.0 / ratioClamped;
        fold = armEdge ? foldNow : (foldNow > 0.5 ? 1.0 : fold);
        if (armEdge) v = 1.0;
        else if (stopPressed || (finishEdge && fin == 0.0)) v = manualSafe;
        if (finishEdge && fold > 0.5) v = 1.0;
        if (armEdge || finishEdge || stopPressed) {
            wrapLenCur = std::max(1.0, wlen);
            cycleInc = masterLen < 0.5 ? wrapLenCur : s * masterLen;
            vBaked = v != 1.0;
            speedForTake = vBaked ? v / manualSafe : 1.0;
            varispeedActive = manualSafe != 1.0 || vBaked || m_hand.active;
            resync = (manualPunchActive || vBaked || m_hand.active) ? 0.0 : 0.0005;
            tailLimit = std::min((int)wrapLenCur + kSeam + 3, kMaxLen - 1);
        }
        if (armEdge) coff = 0.0;
        else if (finishEdge) coff = wrapAbs(s * (coff + turns * masterLen), wrapLenCur);
        else if (gateCur > 0.5) coff = coff + turns * masterLen;
        else if (turns != 0.0) coff = wrapAbs(coff + turns * cycleInc, wrapLenCur);

        const bool positionUnread = gateCur != 0.0 && !varispeedActive && !armEdge && !finishEdge && i != n - 1;
        if (!positionUnread) {
            const double absPos = wrapAbs(s * (masterPhase - rsm) + latencyBias + coff, wrapLenCur);
            const bool fadesAwayFromWhereItIs = wipe >= 0.5 && !armEdge && !finishEdge;
            const double hand = m_hand.active ? m_hand.speedAt(i, n, vBaked) : 1.0;
            if (fadesAwayFromWhereItIs) {
                rpos = wrapAbs(rpos + speedClamped * s * speedForTake * hand, wrapLenCur);
            } else if (armEdge || finishEdge || !varispeedActive) {
                rpos = absPos;
            } else {
                const double half = wrapLenCur * 0.5;
                const double delta = wrapAbs(absPos - rpos + half, wrapLenCur) - half;
                rpos = wrapAbs(rpos + speedClamped * s * speedForTake * hand + delta * resync, wrapLenCur);
            }
        }

        const double gateNow = gateCur;
        if (finishEdge && (double)widx + 1.0 >= wrapLenCur) tailEnd = widx;
        const bool tailWrite = gateNow == 0.0 && tailEnd >= 0 && tailEnd < tailLimit;
        if (tailWrite) tailEnd++;
        if (gateNow != 0.0 || tailWrite) {
            const float writeVal = in.prevFiltIn[i] * (float)(1.0 - wipe);
            if (!L.track.write(tailWrite ? tailEnd : widx, writeVal)) m_droppedWrites++;
        } else if (tailEnd < 0 && !L.track.empty()) {
            L.track.write(widx, 0.0f);
        }

        audible += std::max(-kStopFadeStep, std::min(kStopFadeStep, audibleTarget - audible));
        float out = 0.0f;
        if (wantRead && gateNow == 0.0 && !L.track.empty() && m_movedLooper >= 0) {
            float d = 0.0f;
            double at = rpos;
            if (!renderMoved(L, &at, 1, wrapLenCur, 1.0f, &d)) d = 0.0f;
            out = (float)((double)d * audible * levelGain);
        } else if (wantRead && gateNow == 0.0 && !L.track.empty()) {
            const double wrapLen = wrapLenCur;
            const int base = (int)rpos;
            const bool tailReady = tailEnd >= (int)wrapLen + kSeam + 3;
            float tap[4];
            if (base >= 1 && ((double)(base + 2) < wrapLen || tailReady) && base + 2 < kMaxLen) {
                L.track.read4(base - 1, tap);
            } else {
                for (int k = 0; k < 4; k++)
                    tap[k] = L.track.read((int)wrapAbs((double)(base - 1 + k), wrapLen) % kMaxLen);
            }
            float d = catmullRom((float)(rpos - std::floor(rpos)), tap[0], tap[1], tap[2], tap[3]);
            if (tailReady && rpos < (double)kSeam) {
                const double past = wrapLen + rpos;
                L.track.read4((int)past - 1, tap);
                const float continuation = catmullRom((float)(past - std::floor(past)), tap[0], tap[1], tap[2], tap[3]);
                d = continuation + (float)(rpos / (double)kSeam) * (d - continuation);
            }
            out = (float)((double)d * audible * levelGain);
        }
        if (out != 0.0f && m_hand.fades()) out *= m_hand.loudAt(i, n);
        if (solo) solo[i] = out;
        if (out != 0.0f) {
            soloSilent = false;
            loopSum[i] += out;
        }
        m_blockOut[i] = out;
    }
    peak = soloSilent ? silentPeak(peak) : decayedPeak(peak, m_blockOut, n);

    if (wipe >= 0.5 && audible == 0.0) {
        L.track.clear();
        L.finished = false;
        tailEnd = -1;
    }
    L.audible = audible;
    L.soloSilent = solo ? soloSilent : false;
    L.fin = fin; L.act = act; L.wlen = wlen; L.rsm = rsm; L.coff = coff; L.rpos = rpos;
    L.gate = gatePrev; L.s = s; L.v = v; L.fold = fold; L.widx = widx; L.tailEnd = tailEnd; L.recPrev = recPrev;
    L.levelPeak = peak;
    L.level = peak;
    L.writeIdx = (float)widx;
    L.wrapLen = (float)std::max(1.0, wlen);
    L.readPos = (float)rpos;
    L.stateFlags = (float)(fin * 2.0 + act * 4.0 + gatePrev * 8.0);
}

}
