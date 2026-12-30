#ifndef ALOOP_LOOP_READER_H
#define ALOOP_LOOP_READER_H

#include "four_lanes.h"
#include "sample_pool.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

namespace aloop {

class LoopReader {
public:
    static constexpr int kSemitones = 12;
    static constexpr int kStartFade = 240;
    static constexpr int kSpliceFade = 384;
    static constexpr double kReach = 576.0;
    static constexpr double kRounding = 1.0e-6;
    static constexpr double kDecidesEvery = 64.0;
    static constexpr double kLooksForQuietEvery = 8.0 * kDecidesEvery;
    static constexpr double kLandWithin = 224.0;
    static constexpr double kAttackLasts = 240.0;
    static constexpr double kLeastWay = 144.0;
    static constexpr double kHardlyEarly = 24.0;
    static constexpr int kShortestLanding = 48;
    static constexpr int kShortestSplice = 96;
    static constexpr int kLongestBlock = 128;
    static constexpr int kSearchReach = 480;
    static constexpr int kCompared = 480;
    static constexpr int kCoarse = 6;
    static constexpr int kLanes = 8;

    struct Head {
        double shift = 0.0;
        double drift = 0.0;
        double ratio = 1.0;
    };

    static double ratioOf(float dial) { return std::exp2((double)semitonesOf(dial) / 12.0); }
    static int semitonesOf(float dial) { return (int)std::lround((std::clamp((double)dial, 0.0, 1.0) - 0.5) * 2.0 * kSemitones); }

    static double shiftOf(float dial, double loopLength, double sixteenth) {
        const double steps = std::max(1.0, std::round(loopLength / std::max(1.0, sixteenth)));
        const double step = std::round(std::clamp((double)dial, 0.0, 1.0) * (steps - 1.0));
        return step * loopLength / steps;
    }

    bool resting() const { return m_now.ratio == 1.0 && m_now.shift == 0.0 && m_now.drift == 0.0 && m_fadeLeft == 0; }
    void reset() { *this = LoopReader(); }

    void standAtOnce(double shift, double ratio) {
        m_now = { shift, 0.0, ratio };
        m_attacks.forget();
        m_fadeLeft = 0;
    }

    template <class Gather>
    void aim(double shift, double ratio, double place, double loopLength, int& searchesLeft, Gather&& gather) {
        if (place + 0.5 * loopLength < m_placeBefore) m_dueAtTheTop = true;
        m_placeBefore = place;
        if (ratio == 1.0) m_attacks.forget();
        else m_attacks.lookAhead(shift, place + shift, m_travelled, gather);
        m_travelled = 0.0;
        if (m_fadeLeft > 0) return;
        const double drift = ratio == 1.0 ? 0.0 : m_now.drift;
        if (shift != m_now.shift || ratio != m_now.ratio || drift != m_now.drift) return moveTo({ shift, drift, ratio }, kStartFade);
        if (ratio == 1.0) {
            m_dueAtTheTop = false;
            return;
        }
        const double next = m_attacks.next(), last = m_attacks.last();
        if (next <= kLandWithin) return moveTo({ shift, (1.0 - ratio) * next, ratio }, std::max(kShortestLanding, (int)(next / m_pace)));
        const double cell = std::floor(place / kDecidesEvery + kRounding) * kDecidesEvery;
        const double pastTheCell = place - cell, drifted = (ratio - 1.0) * pastTheCell;
        const double there = m_now.drift - drifted, ahead = next + pastTheCell;
        if (m_dueAtTheTop && std::fmod(cell, kLooksForQuietEvery) == 0.0 && m_attacks.quiet(cell + shift + there, gather) && m_attacks.quiet(cell + shift, gather)) {
            m_dueAtTheTop = false;
            return moveTo({ shift, drifted, ratio }, kSpliceFade);
        }
        const bool runsAhead = ratio > 1.0;
        const double notBeforeTheAttack = (1.0 - ratio) * std::min(ahead, Attacks::kSeesAhead);
        const bool attackKnown = ahead < Attacks::kSeesAhead;
        const double framesToTheAttack = (ahead - there) / (ratio * m_pace);
        const bool wouldBeEarly = attackKnown && there > notBeforeTheAttack + kHardlyEarly && framesToTheAttack < kSpliceFade + kLongestBlock;
        const bool beyond = runsAhead ? there >= kReach : there <= -kReach;
        const int untilTheTop = (int)std::min(1.0e6, (loopLength - cell) / m_pace);
        const int fromTheCell = std::min({ kSpliceFade, (int)std::min(1.0e6, (ahead - kLandWithin) / m_pace), untilTheTop }), fade = fromTheCell - (int)(pastTheCell / m_pace);
        if (fromTheCell < kShortestSplice || (!beyond && !wouldBeEarly)) return;
        const bool goesBack = runsAhead || wouldBeEarly;
        const double pastTheLast = last + pastTheCell - kDecidesEvery + kAttackLasts;
        double highest = !runsAhead || attackKnown ? std::min(kReach + kSearchReach, notBeforeTheAttack) : there - kLeastWay;
        if (goesBack) highest = std::min(highest, there - kLeastWay);
        const double lowest = goesBack ? std::max(pastTheLast, std::min(-kReach, highest) - 2.0 * kSearchReach) : there + kLeastWay;
        const double from = std::max(lowest, highest - 2.0 * kSearchReach);
        if (goesBack && from > there - kLeastWay) return;
        if (searchesLeft > 0) {
            searchesLeft--;
            const double middle = from + kSearchReach;
            const int lags = std::clamp((int)(highest - from), kCoarse, 2 * kSearchReach);
            moveTo({ shift, middle + bestLag(cell + shift + there, cell + shift + middle, lags, gather) + drifted, ratio }, fade);
        } else if (std::fabs(there) > 3.0 * kReach) {
            moveTo({ shift, from + drifted, ratio }, fade);
        }
    }

    struct Heads {
        double now, before;
        double perStep, perStepBefore;
        float share, shareStep;
        bool two;
    };

    Heads advance(int n, double pace) {
        m_pace = pace;
        m_travelled += pace * (double)n;
        const double perStep = (m_now.ratio - 1.0) * pace, perStepBefore = (m_before.ratio - 1.0) * pace;
        const Heads h{ m_now.shift + m_now.drift, m_before.shift + m_before.drift, perStep, perStepBefore, 1.0f - (float)m_fadeLeft / (float)m_fadeLength, 1.0f / (float)m_fadeLength, m_fadeLeft > 0 };
        m_now.drift += perStep * (double)n;
        m_before.drift += perStepBefore * (double)n;
        m_fadeLeft = std::max(0, m_fadeLeft - n);
        return h;
    }

private:
    class Attacks {
    public:
        static constexpr double kSeesAhead = 1408.0;

        double next() const {
            for (int k = 0; k < m_count; k++) if (m_ahead[k] > 0.0) return m_ahead[k];
            return kFarAway;
        }
        double last() const {
            double latest = -kFarAway;
            for (int k = 0; k < m_count; k++) if (m_ahead[k] <= 0.0) latest = m_ahead[k];
            return latest;
        }
        void forget() {
            m_count = 0;
            m_scanned = 0.0;
            m_loudestPower = 0.0f;
        }

        template <class Gather>
        bool quiet(double at, Gather&& gather) const {
            float x[kListensFor];
            gather((int)std::floor(at), kListensFor, x);
            return powerSum(x, kListensFor) < kQuietShare * m_loudestPower * (float)(kListensFor / kStep);
        }

        template <class Gather>
        void lookAhead(double shift, double place, double travelled, Gather&& gather) {
            if (shift != m_shift) forget();
            m_shift = shift;
            m_scanned -= travelled;
            for (int k = 0; k < m_count; k++) m_ahead[k] -= travelled;
            if (m_count > 0 && m_ahead[0] < -kRemembered) dropTheFirst();
            if (m_scanned < 0.0) m_scanned = 0.0;
            if (place < m_placeScanned) m_scanned -= (place + m_scanned) - std::floor((place + m_scanned) / kStep + LoopReader::kRounding) * kStep;
            m_placeScanned = place;
            const int steps = std::min(kMostSteps, (int)((kSeesAhead - m_scanned) / kStep));
            if (steps <= 0) return;
            float x[kMostSteps * kStep + 2];
            gather((int)std::floor(place + m_scanned + kRounding) - 2, steps * kStep + 2, x);
            for (int s = 0; s < steps; s++, m_scanned += kStep) {
                const float* const t = x + s * kStep;
                float edges[kStep];
                for (int i = 0; i < kStep; i++) edges[i] = t[i + 2] - 2.0f * t[i + 1] + t[i];
                m_loudestPower = std::max(m_loudestPower, powerSum(t + 2, kStep));
                const float loudest = std::sqrt(powerSum(edges, kStep) * (2.0f / kStep));
                m_since += kStep;
                if (loudest > kLouderThanBefore * m_before + kFloor && m_since > kBetweenAttacks) {
                    m_since = 0;
                    if (m_count == kKept) dropTheFirst();
                    m_ahead[m_count++] = m_scanned - kBeginsBefore;
                }
                m_before += (loudest - m_before) * (loudest > m_before ? kRises : kFalls);
            }
        }

    private:
        static constexpr int kKept = 4, kStep = 16, kMostSteps = 16, kBetweenAttacks = 1920, kListensFor = 512;
        static constexpr float kQuietShare = 0.01f;
        static constexpr double kFarAway = 1.0e9, kRemembered = 2400.0, kBeginsBefore = 16.0;
        static constexpr float kLouderThanBefore = 1.8f, kFloor = 3.0e-4f, kRises = 0.2f, kFalls = 0.04f;

        void dropTheFirst() {
            for (int k = 1; k < m_count; k++) m_ahead[k - 1] = m_ahead[k];
            m_count--;
        }

        double m_ahead[kKept] = {};
        int m_count = 0;
        double m_scanned = 0.0;
        double m_placeScanned = 0.0;
        double m_shift = 0.0;
        float m_before = 0.0f;
        float m_loudestPower = 0.0f;
        int m_since = 0;
    };

    void moveTo(const Head& next, int frames) {
        m_before = m_now;
        m_now = next;
        m_fadeLeft = m_fadeLength = frames;
    }

    struct Match {
        int lag = 0;
        float between = 0.0f;
    };

    static Match mostAlike(const float* here, const float* there, int n, int lags) {
        float power = 1.0e-6f + productOfEights(there, there, n), most = -1.0e30f, before = 0.0f, beforeTheBest = 0.0f, afterTheBest = 0.0f;
        int best = 0;
        for (int k = 0; k < lags; k++) {
            const float both = productOfEights(here, there + k, n), like = both * std::fabs(both) / std::max(1.0e-6f, power);
            if (like > most) {
                most = like;
                best = k;
                beforeTheBest = before;
            }
            if (k == best + 1) afterTheBest = like;
            before = like;
            power += there[k + n] * there[k + n] - there[k] * there[k];
        }
        const float curve = beforeTheBest + afterTheBest - 2.0f * most;
        const bool hasNeighbours = best > 0 && best < lags - 1 && curve < 0.0f;
        return { best, hasNeighbours ? std::clamp(0.5f * (beforeTheBest - afterTheBest) / curve, -0.5f, 0.5f) : 0.0f };
    }

    static void thin(const float* x, float* out, int count) {
        for (int k = 0; k < count; k++) {
            float sum = 0.0f;
            for (int j = 0; j < kCoarse; j++) sum += x[k * kCoarse + j];
            out[k] = sum;
        }
    }

    template <class Gather>
    static double bestLag(double from, double towards, int lags, Gather&& gather) {
        constexpr int kWide = kCompared + 2 * kSearchReach, kThinCompared = kCompared / kCoarse, kThinWide = kWide / kCoarse;
        constexpr int kFineLags = 2 * kCoarse + 1, kFineCompared = kCompared / 2;
        static_assert(kThinCompared % kLanes == 0 && kFineCompared % kLanes == 0);
        float here[kCompared], there[kWide + 1], thinHere[kThinCompared], thinThere[kThinWide + 1] = {};
        gather((int)std::floor(from), kCompared, here);
        gather((int)std::floor(towards) - kSearchReach, kWide + 1, there);
        thin(here, thinHere, kThinCompared);
        thin(there, thinThere, kThinWide);
        const int middle = kCoarse * mostAlike(thinHere, thinThere, kThinCompared, std::min(kThinWide - kThinCompared, lags / kCoarse) + 1).lag;
        const int first = std::clamp(middle - kCoarse, 0, kWide - kCompared - kFineLags);
        const Match match = mostAlike(here, there + first, kFineCompared, kFineLags);
        return (double)(first + match.lag - kSearchReach) + (double)match.between + (std::floor(towards) - towards) - (std::floor(from) - from);
    }

    Head m_now, m_before;
    Attacks m_attacks;
    double m_pace = 1.0;
    double m_travelled = 0.0;
    double m_placeBefore = 0.0;
    bool m_dueAtTheTop = false;
    int m_fadeLeft = 0;
    int m_fadeLength = kStartFade;
};

}

#endif
