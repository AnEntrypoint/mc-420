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

class GatePeriodClock {
public:
    GatePeriodClock(double phaseSamples, double phaseSlope, double beatLenSamples, double periodBeats)
        : m_phaseSamples(phaseSamples),
          m_phaseSlope(phaseSlope),
          m_beatLenSamples(beatLenSamples),
          m_periodBeats(periodBeats),
          m_periodsPerSample(1.0 / (beatLenSamples * periodBeats)) {}

    double periodsAt(int frame) const { return (m_phaseSamples + (double)frame * m_phaseSlope) / m_beatLenSamples / m_periodBeats; }

    double periodsByReciprocalAt(int frame) const { return (m_phaseSamples + (double)frame * m_phaseSlope) * m_periodsPerSample; }

    double periodsPerFrame() const { return m_phaseSlope * m_periodsPerSample; }

    int firstFrameOutside(int first, int n, double period, double from, double until) const {
        const double at = periodsAt(first) - period;
        const double step = periodsPerFrame();
        double framesInside = (double)(n - first);
        if (step > 0.0) framesInside = std::ceil((until - at) / step);
        else if (step < 0.0) framesInside = std::floor((at - from) / -step) + 1.0;
        int end = n;
        if (framesInside < (double)(n - first)) end = first + (framesInside < 1.0 ? 1 : (int)framesInside);
        while (end > first + 1 && !inside(end - 1, period, from, until)) end--;
        while (end < n && inside(end, period, from, until)) end++;
        return end;
    }

private:
    bool inside(int frame, double period, double from, double until) const {
        const double phase01 = periodsAt(frame) - period;
        return phase01 >= from && phase01 < until;
    }

    double m_phaseSamples;
    double m_phaseSlope;
    double m_beatLenSamples;
    double m_periodBeats;
    double m_periodsPerSample;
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

inline void writeGateSmooth(float* out, int count, const GatePeriodClock& clock, int first, double period, const GatePiece& piece) {
    for (int k = 0; k < count; k++) {
        const double x = (clock.periodsByReciprocalAt(first + k) - period - piece.centre) * piece.perSpan;
        out[k] = (float)(piece.offset + piece.scale * (x * x * (3.0 - 2.0 * x)));
    }
}

inline void writeGatePiece(const GatePiece& piece, const GatePeriodClock& clock, double period, double phase01, int first, int count, float* out) {
    switch (piece.curve) {
    case GateCurve::Level:
        writeGateLevel(out, count, piece.offset);
        return;
    case GateCurve::Sine: {
        const double angle = (phase01 - piece.centre) * piece.perSpan;
        const RememberedStep step = rememberedGateRotation(clock.periodsPerFrame() * piece.perSpan);
        writeGateRotation(out, count, piece.offset, piece.scale, std::sin(angle), std::cos(angle), step.first, step.second);
        return;
    }
    case GateCurve::Exp:
        writeGateGeometric(out, count, piece.offset, piece.scale, std::exp((phase01 - piece.centre) * piece.perSpan),
                           rememberedGateRatio(clock.periodsPerFrame() * piece.perSpan));
        return;
    case GateCurve::Smooth:
        writeGateSmooth(out, count, clock, first, period, piece);
        return;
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
        const int end = clock.firstFrameOutside(first, n, period, piece.startsAt, shape.endOf(index));
        writeGatePiece(piece, clock, period, phase01, first, end - first, gateOut + first);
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

inline void fillGrooveBlock(const GrooveBlock& g, int n, double* phaseOut, float* gateOut, float& gateMin, float& gateMax) {
    const double lastPhase = g.phaseSamples + (double)(n - 1) * g.phaseSlope;
    double blockOffset = 0.0;
    bool offsetVaries = false;
    if (g.swingDelaySamples > 0.0) {
        const double firstCell = std::floor(g.phaseSamples / g.beatLenSamples / g.swingGridBeats);
        const double lastCell = std::floor(lastPhase / g.beatLenSamples / g.swingGridBeats);
        offsetVaries = firstCell != lastCell;
        if (isOddCell(firstCell)) blockOffset = -g.swingDelaySamples;
    }
    if (offsetVaries) {
        for (int i = 0; i < n; i++) {
            const double p = g.phaseSamples + (double)i * g.phaseSlope;
            const double offset = isOddCell(std::floor(p / g.beatLenSamples / g.swingGridBeats)) ? -g.swingDelaySamples : 0.0;
            phaseOut[i] = foldOnce(p + offset, g.loopLenSamples);
        }
    } else {
        for (int i = 0; i < n; i++) {
            const double p = g.phaseSamples + (double)i * g.phaseSlope;
            phaseOut[i] = foldOnce(p + blockOffset, g.loopLenSamples);
        }
    }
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
