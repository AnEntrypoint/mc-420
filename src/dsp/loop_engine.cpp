#include "loop_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace aloop {

namespace {

inline double wrapAbs(double p, double len) {
    return p - std::floor(p / len) * len;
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

bool LoopEngine::dormant(const Looper& L) const {
    return L.track.empty() && L.gate < 0.5 && L.rec < 0.5f && L.recPrev < 0.5f;
}

void LoopEngine::compute(int n, const Inputs& in, float* loopSum, float* const* solos) {
    if (n > (int)sizeof m_turns) n = (int)sizeof m_turns;
    const float halfMaster = in.masterLen * 0.5f;
    float prev = m_masterPhasePrev;
    for (int i = 0; i < n; i++) {
        float p = in.masterPhase[i];
        const float step = p - prev;
        m_turns[i] = (signed char)((step < -halfMaster ? 1 : 0) - (step > halfMaster ? 1 : 0));
        prev = p;
    }
    m_masterPhasePrev = prev;
    if (m_levelDecayN != n) {
        m_levelDecayN = n;
        m_levelDecayPow = (float)std::pow((double)m_levelDecay, (double)n);
    }

    std::memset(loopSum, 0, sizeof(float) * (size_t)n);
    int active = 0;
    for (int lp = 0; lp < kLoopers; lp++) {
        Looper& L = m_loopers[lp];
        float* solo = solos ? solos[lp] : nullptr;
        if (dormant(L)) {
            if (L.finishReq > 0.5f) L.fin = 1.0;
            L.recPrev = L.rec;
            L.levelPeak *= m_levelDecayPow;
            if (L.levelPeak < 1e-30f) L.levelPeak = 0.0f;
            L.level = L.levelPeak;
            L.stateFlags = (float)(L.fin * 2.0 + L.act * 4.0 + L.gate * 8.0);
            L.wrapLen = (float)std::max(1.0, L.wlen);
            L.writeIdx = (float)L.widx;
            L.readPos = (float)L.rpos;
            if (solo && !L.soloSilent) std::memset(solo, 0, sizeof(float) * (size_t)n);
            L.soloSilent = true;
            continue;
        }
        active++;
        runLooper(L, n, in, solo, loopSum);
    }
    m_activeLoopers = active;
}

void LoopEngine::skip(int64_t frames, const Inputs& in) {
    if (frames <= 0) return;
    const double masterLen = in.masterLen;
    const double manualSafe = std::max(0.1, std::fabs((double)in.manualSpeed));
    double turns = 0.0;
    if (masterLen >= 0.5) {
        const double position = (double)m_masterPhasePrev + (double)frames * (double)in.effSpeed / manualSafe;
        turns = std::floor(position / masterLen);
        m_masterPhasePrev = (float)(position - turns * masterLen);
    }
    for (Looper& L : m_loopers) {
        if (dormant(L)) continue;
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
    const float decay = m_levelDecay;
    bool soloSilent = true;
    double wrapLenCur = std::max(1.0, wlen);
    double cycleInc = masterLen < 0.5 ? wrapLenCur : s * masterLen;
    bool vBaked = v != 1.0;
    double speedForTake = vBaked ? v / manualSafe : 1.0;
    bool varispeedActive = manualSafe != 1.0 || vBaked;
    double resync = (manualPunchActive || vBaked) ? 0.0 : 0.0005;
    int tailLimit = std::min((int)wrapLenCur + kSeam + 3, kMaxLen - 1);

    if (wipe >= 0.5) {
        tailEnd = -1;
        if (audible == 0.0) L.track.clear();
    }

    for (int i = 0; i < n; i++) {
        const double masterPhase = in.masterPhase[i];
        const double turns = (double)m_turns[i];
        const bool armEdge = recHigh && recPrev < 0.5f;
        recPrev = L.rec;

        if (armEdge) {
            rsm = masterPhase;
            L.track.clear();
            tailEnd = -1;
        }
        fin = armEdge ? 0.0 : (finishReqHigh ? 1.0 : fin);
        const bool keepAlive = recHigh || fin != 0.0;
        act = armEdge ? 1.0 : (keepAlive ? act : 0.0);

        const double gateCur = (act > 0.5 ? 1.0 : 0.0) * (1.0 - fin * ((double)widx >= finishTarget ? 1.0 : 0.0));
        if (armEdge) widx = 0;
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
        }
        if (armEdge) s = 1.0;
        else if (finishEdge) s = masterLen < 0.5 ? 1.0 : 1.0 / ratioClamped;
        fold = armEdge ? foldNow : (foldNow > 0.5 ? 1.0 : fold);
        if (armEdge) v = 1.0;
        else if (finishEdge) v = fold > 0.5 ? 1.0 : manualSafe;
        if (armEdge || finishEdge) {
            wrapLenCur = std::max(1.0, wlen);
            cycleInc = masterLen < 0.5 ? wrapLenCur : s * masterLen;
            vBaked = v != 1.0;
            speedForTake = vBaked ? v / manualSafe : 1.0;
            varispeedActive = manualSafe != 1.0 || vBaked;
            resync = (manualPunchActive || vBaked) ? 0.0 : 0.0005;
            tailLimit = std::min((int)wrapLenCur + kSeam + 3, kMaxLen - 1);
        }
        if (armEdge) coff = 0.0;
        else if (finishEdge) coff = wrapAbs(s * (coff + turns * masterLen), wrapLenCur);
        else if (gateCur > 0.5) coff = coff + turns * masterLen;
        else if (turns != 0.0) coff = wrapAbs(coff + turns * cycleInc, wrapLenCur);

        const double absPos = wrapAbs(s * (masterPhase - rsm) + latencyBias + coff, wrapLenCur);
        if (armEdge || finishEdge || !varispeedActive) {
            rpos = absPos;
        } else {
            const double half = wrapLenCur * 0.5;
            const double delta = wrapAbs(absPos - rpos + half, wrapLenCur) - half;
            rpos = wrapAbs(rpos + speedClamped * s * speedForTake + delta * resync, wrapLenCur);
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
        if (wantRead && gateNow == 0.0 && !L.track.empty()) {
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
        if (solo) solo[i] = out;
        if (out != 0.0f) {
            soloSilent = false;
            loopSum[i] += out;
        }
        const float a = std::fabs(out);
        const float decayed = peak * decay;
        peak = a > decayed ? a : decayed;
    }

    if (wipe >= 0.5 && audible == 0.0) L.track.clear();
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
