#ifndef ALOOP_CAUGHT_MOVES_H
#define ALOOP_CAUGHT_MOVES_H

#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

namespace aloop {

template <int Lanes>
class CaughtMoves {
public:
    static constexpr double kLetGoAfterBeats = 1.0;
    static constexpr double kMoveLastsBeats = 4.0;
    static constexpr float kMoveLeavesBy = 0.08f;
    static constexpr float kMoveComesBackWithin = 0.05f;
    static constexpr double kLongestBeats = 128.0;
    static constexpr double kLateFinishShare = 0.125;
    static constexpr double kPauseBeats = 0.125;
    static constexpr float kGlidesOverPauseBelow = 2.5f / 127.0f;
    static constexpr double kStepAfterPauseBeats = 1.0 / 32.0;
    static constexpr double kFinestBeats = 1.0 / 96.0;
    static constexpr double kJumpBeats = 0.25;
    static constexpr float kSameValue = 1.0f / 4096.0f;
    static constexpr unsigned kGlideMs = 8;
    static constexpr int64_t kOldestTurnMicros = 200000;

    void standsAt(double beat, double bpm, int64_t atMicros, double phraseBeats, bool loopsPlay) {
        if (m_known) {
            const double jump = beat - beatAt(atMicros);
            if (std::fabs(jump) > kJumpBeats) for (Track& t : m_tracks) t.shift(jump);
        }
        m_known = true;
        m_beat = beat;
        m_beatsPerMicro = bpm / 60e6;
        m_atMicros = atMicros;
        m_phraseBeats = phraseBeats;
        m_loopsPlay = loopsPlay && phraseBeats > 0.0 && bpm > 1.0;
        for (int lane = 0; lane < Lanes; lane++)
            if (m_tracks[(size_t)lane].grabbed && m_beat - m_tracks[(size_t)lane].lastTurn >= kLetGoAfterBeats) letGo(lane);
    }
    void standsNowhere() {
        m_known = false;
        m_loopsPlay = false;
        for (int lane = 0; lane < Lanes; lane++) if (m_tracks[(size_t)lane].grabbed) letGo(lane);
    }

    void turned(int lane, float before, float now, int64_t atMicros) {
        if (!isLane(lane)) return;
        Track& t = m_tracks[(size_t)lane];
        if (!t.grabbed && before == now) return;
        const double beat = beatAt(atMicros < m_atMicros - kOldestTurnMicros ? m_atMicros : atMicros);
        if (!m_loopsPlay) {
            if (t.grabbed) letGo(lane);
            if (!t.points.empty()) keepForUndo(lane, before, std::exchange(t, Track{}), beat, true);
            return;
        }
        if (!t.grabbed) {
            m_grabbedFrom[(size_t)lane] = Undo{ lane, before, std::exchange(t, Track{}) };
            t.grabbed = true;
            t.start = beat;
            t.first = t.low = t.high = before;
        }
        t.lastTurn = beat;
        t.low = std::min(t.low, now);
        t.high = std::max(t.high, now);
        t.add(std::max(0.0, beat - t.start), now);
    }

    template <class Apply>
    void replay(Apply&& apply) {
        if (!m_loopsPlay) return;
        for (int lane = 0; lane < Lanes; lane++) {
            Track& t = m_tracks[(size_t)lane];
            if (!t.repeats()) continue;
            const float v = t.valueAt(t.positionOf(m_beat));
            if (std::fabs(v - t.shown) < kSameValue) continue;
            t.shown = apply(lane, v) ? v : -1.0f;
        }
    }

    unsigned msUntilNextChange() const {
        if (!m_known || m_beatsPerMicro <= 0.0) return UINT_MAX;
        double beats = 1e9;
        bool glides = false;
        for (const Track& t : m_tracks) {
            if (t.grabbed) beats = std::min(beats, t.lastTurn + kLetGoAfterBeats - m_beat);
            if (!m_loopsPlay || !t.repeats()) continue;
            const double untilNext = t.beatsUntilItMoves(t.positionOf(m_beat));
            glides = glides || untilNext <= 0.0;
            beats = std::min(beats, untilNext);
        }
        if (beats >= 1e9) return UINT_MAX;
        const unsigned ms = (unsigned)std::max(1.0, std::ceil(beats / m_beatsPerMicro / 1000.0));
        return glides ? kGlideMs : ms;
    }

    bool repeats(int lane) const { return isLane(lane) && m_tracks[(size_t)lane].repeats(); }
    bool runs(int lane) const { return m_loopsPlay && repeats(lane); }
    bool owns(int lane) const { return isLane(lane) && !m_tracks[(size_t)lane].points.empty(); }
    int count() const { return (int)std::count_if(m_tracks.begin(), m_tracks.end(), [](const Track& t) { return t.repeats(); }); }
    double lengthBeats(int lane) const { return repeats(lane) ? m_tracks[(size_t)lane].length : 0.0; }

    bool takeUndoable() { return std::exchange(m_undoIsNew, false); }
    bool canUndo() const { return !m_undo.empty(); }
    template <class Apply>
    void undo(Apply&& apply) {
        if (!canUndo()) return;
        const std::vector<Undo> step = std::exchange(m_undo, {});
        m_gesture.clear();
        m_undoIsNew = false;
        for (const Undo& back : step) {
            apply(back.lane, back.value);
            putBack(back);
        }
    }

    void takeBack(int lane, float value) {
        if (!isLane(lane)) return;
        Track& t = m_tracks[(size_t)lane];
        if (t.grabbed) letGo(lane);
        if (!t.points.empty()) keepForUndo(lane, value, std::exchange(t, Track{}), m_beat, true);
    }

    void drop(int lane) {
        if (!isLane(lane)) return;
        m_grabbedFrom[(size_t)lane] = Undo{};
        m_tracks[(size_t)lane] = Track{};
    }
    void beginFreeing() { m_freed.clear(); }
    bool free(int lane) {
        if (!isLane(lane)) return false;
        Track& t = m_tracks[(size_t)lane];
        if (t.grabbed) letGo(lane);
        if (t.points.empty()) return false;
        m_freed.push_back(Undo{ lane, 0.0f, std::exchange(t, Track{}) });
        return true;
    }
    int freeAll() {
        int freed = 0;
        for (int lane = 0; lane < Lanes; lane++) freed += free(lane) ? 1 : 0;
        return freed;
    }
    void restoreFreed() {
        for (const Undo& back : m_freed) putBack(back);
        m_freed.clear();
    }

    void setAside() {
        m_aside = std::exchange(m_tracks, Tracks{});
        forgetSteps();
    }
    void bringBack() {
        m_tracks = std::exchange(m_aside, Tracks{});
        for (Track& t : m_tracks) if (t.grabbed) t = Track{};
        forgetSteps();
    }
    void forget() {
        m_tracks = Tracks{};
        m_aside = Tracks{};
        forgetSteps();
    }

private:
    struct Point { double at; float value; };
    struct Track {
        std::vector<Point> points;
        double start = 0.0;
        double length = 0.0;
        double lastTurn = 0.0;
        float first = 0.0f;
        float low = 0.0f;
        float high = 0.0f;
        float shown = -1.0f;
        bool grabbed = false;

        bool repeats() const { return !grabbed && !points.empty(); }
        bool cameBack() const { return std::max(high - first, first - low) >= kMoveLeavesBy && std::fabs(points.back().value - first) <= kMoveComesBackWithin; }
        void shift(double beats) {
            start += beats;
            lastTurn += beats;
        }
        void add(double at, float value) {
            if (points.empty()) { points.push_back({ 0.0, value }); return; }
            const Point last = points.back();
            if (at - last.at < kFinestBeats) { points.back().value = value; return; }
            if (at - last.at > kPauseBeats && std::fabs(value - last.value) > kGlidesOverPauseBelow) points.push_back({ at - kStepAfterPauseBeats, last.value });
            points.push_back({ at, value });
            if (at <= kLongestBeats) return;
            const double cut = at - kLongestBeats;
            points.erase(points.begin(), std::find_if(points.begin(), points.end(), [cut](const Point& p) { return p.at >= cut; }));
            const double earliest = points.front().at;
            for (Point& p : points) p.at -= earliest;
            start += earliest;
        }
        void fitTo(double phraseBeats) {
            const double lasts = points.back().at;
            length = phraseBeats;
            while (length * (1.0 + kLateFinishShare) < lasts && length < kLongestBeats) length *= 2.0;
            while (points.size() > 1 && points.back().at >= length) points.pop_back();
        }
        double positionOf(double beat) const {
            const double at = std::fmod(beat - start, length);
            return at < 0.0 ? at + length : at;
        }
        typename std::vector<Point>::const_iterator after(double at) const {
            return std::upper_bound(points.begin(), points.end(), at, [](double t, const Point& p) { return t < p.at; });
        }
        float valueAt(double at) const {
            const auto next = after(at);
            if (next == points.begin()) return next->value;
            const Point& from = *(next - 1);
            if (next == points.end()) return from.value;
            return from.value + (next->value - from.value) * (float)((at - from.at) / (next->at - from.at));
        }
        double beatsUntilItMoves(double at) const {
            auto next = after(at);
            float here = next == points.begin() ? next->value : (next - 1)->value;
            for (; next != points.end(); ++next) {
                if (std::fabs(next->value - here) < kSameValue) continue;
                const double from = next == points.begin() ? next->at : (next - 1)->at;
                return std::max(0.0, from - at);
            }
            return points.size() < 2 ? 1e9 : length - at;
        }
    };
    using Tracks = std::array<Track, (size_t)Lanes>;
    struct Undo {
        int lane = -1;
        float value = 0.0f;
        Track track;
    };

    static bool isLane(int lane) { return lane >= 0 && lane < Lanes; }
    double beatAt(int64_t atMicros) const { return m_beat + (double)(atMicros - m_atMicros) * m_beatsPerMicro; }

    void letGo(int lane) {
        Track& t = m_tracks[(size_t)lane];
        Undo from = std::exchange(m_grabbedFrom[(size_t)lane], Undo{});
        t.grabbed = false;
        const double lastTurn = t.lastTurn;
        const bool isMove = m_phraseBeats > 0.0 && (t.points.back().at >= kMoveLastsBeats || t.cameBack());
        if (isMove) {
            t.shown = t.points.back().value;
            t.fitTo(m_phraseBeats);
        } else t = Track{};
        const bool wasWorthUndoing = isMove || !from.track.points.empty();
        keepForUndo(lane, from.value, std::move(from.track), lastTurn, wasWorthUndoing);
    }
    void keepForUndo(int lane, float value, Track&& track, double turnedAt, bool worthUndoing) {
        if (turnedAt != m_gestureTurnedAt) {
            m_gesture.clear();
            m_gestureIsWorthUndoing = false;
        }
        m_gestureTurnedAt = turnedAt;
        m_gesture.push_back(Undo{ lane, value, std::move(track) });
        m_gestureIsWorthUndoing = m_gestureIsWorthUndoing || worthUndoing;
        if (!m_gestureIsWorthUndoing) return;
        m_undo = m_gesture;
        m_undoIsNew = true;
    }
    void putBack(const Undo& back) {
        m_grabbedFrom[(size_t)back.lane] = Undo{};
        m_tracks[(size_t)back.lane] = back.track;
        m_tracks[(size_t)back.lane].shown = -1.0f;
    }
    void forgetSteps() {
        for (Undo& u : m_grabbedFrom) u = Undo{};
        for (Track& t : m_tracks) t.shown = -1.0f;
        m_undo.clear();
        m_gesture.clear();
        m_undoIsNew = false;
        m_freed.clear();
    }

    Tracks m_tracks;
    Tracks m_aside;
    std::array<Undo, (size_t)Lanes> m_grabbedFrom;
    std::vector<Undo> m_freed;
    std::vector<Undo> m_undo;
    std::vector<Undo> m_gesture;
    double m_gestureTurnedAt = 0.0;
    bool m_gestureIsWorthUndoing = false;
    bool m_undoIsNew = false;
    bool m_known = false;
    bool m_loopsPlay = false;
    double m_beat = 0.0;
    double m_beatsPerMicro = 0.0;
    double m_phraseBeats = 0.0;
    int64_t m_atMicros = 0;
};

}

#endif
