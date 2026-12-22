#ifndef ALOOP_GROOVE_GATE_H
#define ALOOP_GROOVE_GATE_H

#include <cmath>
#include <cstdint>

#include "remembered_math.h"

namespace aloop {

inline bool isOddCell(double cellIndex) {
    return ((int64_t)cellIndex & 1) != 0;
}

struct GrooveBlock {
    double phaseSamples;
    double phaseSlope;
    double beatLenSamples;
    double swingGridBeats;
    double swingDelaySamples;
    int gateMode;
    double gatePeriodBeats;
    double gateRamp01;
    double loopLenSamples;
};

struct RememberedStep {
    double argument;
    double first;
    double second;
};

inline RememberedStep rememberedGateRotation(double angle) {
    static thread_local RememberedStep last = {0.0, 1.0, 0.0};
    if (angle != last.argument) {
        last.argument = angle;
        last.first = std::cos(angle);
        last.second = std::sin(angle);
    }
    return last;
}

inline double rememberedGateRatio(double x) {
    static thread_local RememberedStep last = {0.0, 1.0, 0.0};
    if (x != last.argument) {
        last.argument = x;
        last.first = std::exp(x);
    }
    return last.first;
}

enum class GateCurve { Level, Sine, Exp, Smooth };

struct GatePiece {
    double startsAt = 0.0;
    GateCurve curve = GateCurve::Level;
    double offset = 1.0;
    double scale = 0.0;
    double centre = 0.0;
    double perSpan = 0.0;
};

class GateShape {
public:
    static constexpr double kDuty = 0.5;
    static constexpr double kDuckFloor = 0.12;
    static constexpr double kReleaseFrac = 0.18;
    static constexpr double kSwellRiseFrac = 0.7;

    bool builtFor(int mode, double ramp01) const { return mode == m_mode && ramp01 == m_ramp01; }

    void build(int mode, double ramp01) {
        m_mode = mode;
        m_ramp01 = ramp01;
        m_count = 0;
        switch (mode) {
        case 1:
        case 2:
            buildChop(ramp01);
            break;
        case 3:
            buildDuck(ramp01);
            break;
        case 4:
            buildSwell();
            break;
        default:
            add(GateCurve::Level, 0.0, 1.0, 0.0, 0.0, 0.0);
            break;
        }
    }

    int pieceAt(double phase01) const {
        int index = m_count - 1;
        while (index > 0 && phase01 < m_pieces[index].startsAt) index--;
        return index;
    }

    const GatePiece& piece(int index) const { return m_pieces[index]; }

    double endOf(int index) const { return index + 1 < m_count ? m_pieces[index + 1].startsAt : 1.0; }

private:
    static constexpr int kMaxPieces = 5;
    static constexpr double kPi = 3.14159265358979323846;
    static constexpr double kNegPerReleaseFrac = -1.0 / kReleaseFrac;

    void add(GateCurve curve, double startsAt, double offset, double scale, double centre, double perSpan) {
        GatePiece& piece = m_pieces[m_count++];
        piece.startsAt = startsAt;
        piece.curve = curve;
        piece.offset = offset;
        piece.scale = scale;
        piece.centre = centre;
        piece.perSpan = perSpan;
    }

    void buildChop(double ramp01) {
        const double halfRamp = 0.5 * ramp01 < 0.25 ? 0.5 * ramp01 : 0.25;
        const double anglePerPhase = kPi / ramp01;
        add(GateCurve::Sine, 0.0, 0.5, 0.5, 0.0, anglePerPhase);
        add(GateCurve::Level, halfRamp, 1.0, 0.0, 0.0, 0.0);
        add(GateCurve::Sine, kDuty - halfRamp, 0.5, -0.5, kDuty, anglePerPhase);
        add(GateCurve::Level, kDuty + halfRamp, 0.0, 0.0, 0.0, 0.0);
        add(GateCurve::Sine, 1.0 - halfRamp, 0.5, 0.5, 1.0, anglePerPhase);
    }

    void buildDuck(double ramp01) {
        const double duckStart = 1.0 - ramp01;
        const double releaseDepth = (1.0 - kDuckFloor) / (1.0 - std::exp(duckStart * kNegPerReleaseFrac));
        add(GateCurve::Exp, 0.0, kDuckFloor + releaseDepth, -releaseDepth, 0.0, kNegPerReleaseFrac);
        add(GateCurve::Sine, duckStart, 0.5 * (1.0 + kDuckFloor), 0.5 * (kDuckFloor - 1.0), duckStart + 0.5 * ramp01, kPi / ramp01);
    }

    void buildSwell() {
        add(GateCurve::Smooth, 0.0, 0.0, 1.0, 0.0, 1.0 / kSwellRiseFrac);
        add(GateCurve::Smooth, kSwellRiseFrac, 1.0, -1.0, kSwellRiseFrac, 1.0 / (1.0 - kSwellRiseFrac));
    }

    GatePiece m_pieces[kMaxPieces] = {};
    int m_count = 0;
    int m_mode = -1;
    double m_ramp01 = 0.0;
};

inline const GateShape& rememberedGateShape(int mode, double ramp01) {
    static thread_local GateShape shape;
    if (!shape.builtFor(mode, ramp01)) shape.build(mode, ramp01);
    return shape;
}

template <class Inside>
inline int firstFrameOutside(int first, int n, double framesInside, const Inside& inside) {
    int end = n;
    if (framesInside < (double)(n - first)) end = first + (framesInside < 1.0 ? 1 : (int)framesInside);
    while (end > first + 1 && !inside(end - 1)) end--;
    while (end < n && inside(end)) end++;
    return end;
}

class GatePeriodClock {
public:
    GatePeriodClock(double phaseSamples, double phaseSlope, double beatLenSamples, double periodBeats)
        : m_phaseSamples(phaseSamples),
          m_phaseSlope(phaseSlope),
          m_beatLenSamples(beatLenSamples),
          m_periodBeats(periodBeats),
          m_periodsPerFrame(phaseSlope / (beatLenSamples * periodBeats)) {}

    double periodsAt(int frame) const { return (m_phaseSamples + (double)frame * m_phaseSlope) / m_beatLenSamples / m_periodBeats; }

    double periodsPerFrame() const { return m_periodsPerFrame; }

    double framesUntilLeaving(double phase01, int framesLeft, double from, double until) const {
        if (m_periodsPerFrame > 0.0) return std::ceil((until - phase01) / m_periodsPerFrame);
        if (m_periodsPerFrame < 0.0) return std::floor((phase01 - from) / -m_periodsPerFrame) + 1.0;
        return (double)framesLeft;
    }

    bool inside(int frame, double period, double from, double until) const {
        const double phase01 = periodsAt(frame) - period;
        return phase01 >= from && phase01 < until;
    }

private:
    double m_phaseSamples;
    double m_phaseSlope;
    double m_beatLenSamples;
    double m_periodBeats;
    double m_periodsPerFrame;
};

inline void writeGateLevel(float* out, int count, double level) {
    const float gain = (float)level;
    for (int k = 0; k < count; k++) out[k] = gain;
}

inline void writeGateRotation(float* out, int count, double offset, double scale, double sine, double cosine, double stepCos, double stepSin) {
    for (int k = 0; k < count; k++) {
        out[k] = (float)(offset + scale * sine);
        const double nextSine = sine * stepCos + cosine * stepSin;
        cosine = cosine * stepCos - sine * stepSin;
        sine = nextSine;
    }
}

inline void writeGateGeometric(float* out, int count, double offset, double scale, double value, double ratio) {
    for (int k = 0; k < count; k++) {
        out[k] = (float)(offset + scale * value);
        value *= ratio;
    }
}

inline void writeGateCubic(float* out, int count, double constant, double linear, double square, double cube) {
    for (int k = 0; k < count; k++) {
        const double frame = (double)k;
        out[k] = (float)(((cube * frame + square) * frame + linear) * frame + constant);
    }
}

inline void writeGatePiece(const GatePiece& piece, double periodsPerFrame, double phase01, int count, float* out) {
    switch (piece.curve) {
    case GateCurve::Level:
        writeGateLevel(out, count, piece.offset);
        return;
    case GateCurve::Sine: {
        const double angle = (phase01 - piece.centre) * piece.perSpan;
        const RememberedStep step = rememberedGateRotation(periodsPerFrame * piece.perSpan);
        writeGateRotation(out, count, piece.offset, piece.scale, std::sin(angle), std::cos(angle), step.first, step.second);
        return;
    }
    case GateCurve::Exp:
        writeGateGeometric(out, count, piece.offset, piece.scale, std::exp((phase01 - piece.centre) * piece.perSpan),
                           rememberedGateRatio(periodsPerFrame * piece.perSpan));
        return;
    case GateCurve::Smooth: {
        const double x = (phase01 - piece.centre) * piece.perSpan;
        const double xPerFrame = periodsPerFrame * piece.perSpan;
        const double rise = x * x * (3.0 - 2.0 * x);
        const double risePerFrame = 6.0 * x * xPerFrame * (1.0 - x);
        const double risePerFrameSquared = 3.0 * xPerFrame * xPerFrame * (1.0 - 2.0 * x);
        const double risePerFrameCubed = -2.0 * xPerFrame * xPerFrame * xPerFrame;
        writeGateCubic(out, count, piece.offset + piece.scale * rise, piece.scale * risePerFrame, piece.scale * risePerFrameSquared,
                       piece.scale * risePerFrameCubed);
        return;
    }
    }
}

inline void fillGateBlock(const GrooveBlock& g, int n, float* gateOut, float& gateMin, float& gateMax) {
    const GatePeriodClock clock(g.phaseSamples, g.phaseSlope, g.beatLenSamples, g.gatePeriodBeats);
    const GateShape& shape = rememberedGateShape(g.gateMode, g.gateRamp01);
    float lo = 1.0f, hi = 0.0f;
    int first = 0;
    while (first < n) {
        const double periods = clock.periodsAt(first);
        const double period = std::floor(periods);
        const double phase01 = periods - period;
        const int index = shape.pieceAt(phase01);
        const GatePiece& piece = shape.piece(index);
        const double from = piece.startsAt, until = shape.endOf(index);
        const int end = firstFrameOutside(first, n, clock.framesUntilLeaving(phase01, n - first, from, until),
                                          [&](int frame) { return clock.inside(frame, period, from, until); });
        writeGatePiece(piece, clock.periodsPerFrame(), phase01, end - first, gateOut + first);
        const float opening = gateOut[first], closing = gateOut[end - 1];
        if (opening < lo) lo = opening;
        if (opening > hi) hi = opening;
        if (closing < lo) lo = closing;
        if (closing > hi) hi = closing;
        first = end;
    }
    gateMin = lo;
    gateMax = hi;
}

inline void writeFoldedPhase(double* phaseOut, int first, int end, double phaseSamples, double phaseSlope, double offset, double loopLen) {
    const double opening = (phaseSamples + (double)first * phaseSlope) + offset;
    const double closing = (phaseSamples + (double)(end - 1) * phaseSlope) + offset;
    const double lowest = opening < closing ? opening : closing;
    const double highest = opening < closing ? closing : opening;
    if (lowest >= 0.0 && highest < loopLen) {
        for (int i = first; i < end; i++) phaseOut[i] = (phaseSamples + (double)i * phaseSlope) + offset;
    } else if (lowest > -loopLen && highest < 2.0 * loopLen) {
        for (int i = first; i < end; i++) {
            const double p = (phaseSamples + (double)i * phaseSlope) + offset;
            phaseOut[i] = p < 0.0 ? p + loopLen : (p >= loopLen ? p - loopLen : p);
        }
    } else {
        for (int i = first; i < end; i++) phaseOut[i] = foldOnce((phaseSamples + (double)i * phaseSlope) + offset, loopLen);
    }
}

inline double swingCellAt(const GrooveBlock& g, int frame) {
    return std::floor((g.phaseSamples + (double)frame * g.phaseSlope) / g.beatLenSamples / g.swingGridBeats);
}

inline void fillGroovePhase(const GrooveBlock& g, int n, double* phaseOut) {
    if (!(g.swingDelaySamples > 0.0)) {
        writeFoldedPhase(phaseOut, 0, n, g.phaseSamples, g.phaseSlope, 0.0, g.loopLenSamples);
        return;
    }
    const double cellSamples = g.beatLenSamples * g.swingGridBeats;
    int first = 0;
    while (first < n) {
        const double cell = swingCellAt(g, first);
        const double at = g.phaseSamples + (double)first * g.phaseSlope;
        double framesInside = (double)(n - first);
        if (g.phaseSlope > 0.0) framesInside = std::ceil(((cell + 1.0) * cellSamples - at) / g.phaseSlope);
        else if (g.phaseSlope < 0.0) framesInside = std::floor((at - cell * cellSamples) / -g.phaseSlope) + 1.0;
        const int end = firstFrameOutside(first, n, framesInside, [&](int frame) { return swingCellAt(g, frame) == cell; });
        writeFoldedPhase(phaseOut, first, end, g.phaseSamples, g.phaseSlope, isOddCell(cell) ? -g.swingDelaySamples : 0.0, g.loopLenSamples);
        first = end;
    }
}

inline void fillGrooveBlock(const GrooveBlock& g, int n, double* phaseOut, float* gateOut, float& gateMin, float& gateMax) {
    fillGroovePhase(g, n, phaseOut);
    if (g.gateMode <= 0) {
        for (int i = 0; i < n; i++) gateOut[i] = 1.0f;
        gateMin = 1.0f;
        gateMax = 1.0f;
        return;
    }
    fillGateBlock(g, n, gateOut, gateMin, gateMax);
}

}

#endif
