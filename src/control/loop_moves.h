#ifndef ALOOP_LOOP_MOVES_H
#define ALOOP_LOOP_MOVES_H

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace aloop {

template <int Hosts, int Values, int Loops>
class LoopMoves {
public:
    static constexpr double kCellsPerBeat = 48.0;
    static constexpr int kFewestCells = 48;
    static constexpr int kMostCells = 6144;
    static constexpr int64_t kHandRestsAfterMicros = 120000;
    static constexpr int64_t kSameGestureMicros = 1000000;
    static constexpr int64_t kFurthestGuessMicros = 50000;
    static constexpr float kGlidesOverStepsBelow = 2.5f / 127.0f;
    static constexpr float kSameValue = 1.0f / 4096.0f;
    static constexpr float kUnwritten = -1.0f;
    static constexpr int kNoLoop = -1;

    struct Lane {
        float value = 0.0f;
        float under = 1.0f;
        std::vector<float> cells;
        int clock = kNoLoop;
        bool writes = false;
        int lastCell = 0;
        int lastTurnCell = 0;
        int64_t lastTurnMicros = 0;
        bool operator==(const Lane& o) const { return value == o.value && cells == o.cells; }
    };
    using HostLanes = std::array<Lane, (size_t)Values>;
    using AllLanes = std::array<HostLanes, (size_t)Hosts>;
    using Rests = std::array<float, (size_t)Values>;
    struct Loose {
        int host;
        int v;
        Lane lane;
    };

    explicit LoopMoves(const Rests& rests = Rests{}) {
        for (int v = 0; v < Values; v++) m_resting[(size_t)v].value = rests[(size_t)v];
        m_lanes.fill(m_resting);
    }
    const HostLanes& resting() const { return m_resting; }
    uint32_t changes() const { return m_changes; }

    void loopStandsAt(int loop, double place, double beats, int64_t atMicros) {
        Stand& s = m_loops[(size_t)loop];
        const double went = forward(s.place, place);
        const int64_t took = atMicros - s.atMicros;
        s.perMicro = s.known && took > 0 && went < 0.25 ? went / (double)took : 0.0;
        s.known = beats > 0.0;
        s.place = place;
        s.beats = beats;
        s.atMicros = atMicros;
    }
    void loopIsGone(int loop) { m_loops[(size_t)loop] = Stand{}; }
    bool loopIsKnown(int loop) const { return loop >= 0 && loop < Loops && m_loops[(size_t)loop].known; }

    float value(int host, int v) const { return lane(host, v).value; }
    float under(int host, int v) const { return lane(host, v).under; }
    bool repeats(int host, int v) const { return !lane(host, v).cells.empty(); }
    float at(int host, int v, float place01) const {
        const Lane& l = lane(host, v);
        return l.cells.empty() ? l.value : valueAt(l, std::clamp((double)place01, 0.0, 0.999999));
    }

    void stand(int host, int v, float now) {
        Lane& l = lane(host, v);
        l = Lane{};
        l.value = now;
        m_changes++;
    }

    void standsAt(int host, int v, float heard) { if (lane(host, v).cells.empty()) lane(host, v).value = heard; }

    void flat(int host, int v, float now, int64_t atMicros) {
        remember(host, v, atMicros, true);
        stand(host, v, now);
    }

    void turned(int host, int v, float now, int clock, int64_t atMicros, float under = 1.0f) {
        if (!loopIsKnown(clock)) { flat(host, v, now, atMicros); return; }
        m_changes++;
        Lane& l = lane(host, v);
        const Stand& s = m_loops[(size_t)clock];
        const bool begins = !l.writes || l.clock != clock;
        remember(host, v, atMicros, begins);
        if (begins) {
            l.cells.assign((size_t)std::clamp((int)std::lround(s.beats * kCellsPerBeat), kFewestCells, kMostCells), kUnwritten);
            l.clock = clock;
            l.writes = true;
            l.under = under;
            l.lastCell = l.lastTurnCell = cellOf(l, placeAt(s, atMicros));
        }
        const int count = (int)l.cells.size(), here = cellOf(l, placeAt(s, atMicros));
        const int ahead = distance(l.lastCell, here, count);
        if (ahead <= count / 2) for (int i = 1; i <= ahead; i++) l.cells[(size_t)((l.lastCell + i) % count)] = l.value;
        else for (int i = 0; i <= distance(here, l.lastCell, count); i++) l.cells[(size_t)((here + i) % count)] = now;
        const int since = distance(l.lastTurnCell, here, count);
        if (!begins && since > 0 && since <= count / 2 && std::fabs(now - l.value) <= kGlidesOverStepsBelow)
            for (int i = 1; i <= since; i++) l.cells[(size_t)((l.lastTurnCell + i) % count)] = l.value + (now - l.value) * (float)i / (float)since;
        l.cells[(size_t)here] = now;
        l.value = now;
        if (ahead <= count / 2) l.lastCell = here;
        l.lastTurnCell = here;
        l.lastTurnMicros = atMicros;
    }

    template <class Apply>
    void follow(int64_t nowMicros, Apply&& apply) {
        for (int host = 0; host < Hosts; host++)
            for (int v = 0; v < Values; v++) {
                Lane& l = lane(host, v);
                if (l.cells.empty() || !loopIsKnown(l.clock)) continue;
                const double place = placeAt(m_loops[(size_t)l.clock], nowMicros);
                if (l.writes) {
                    write(l, cellOf(l, place), nowMicros - l.lastTurnMicros >= kHandRestsAfterMicros);
                    m_changes++;
                }
                if (l.writes || l.cells.empty()) continue;
                const float now = valueAt(l, place);
                if (std::fabs(now - l.value) < kSameValue) continue;
                l.value = now;
                apply(host, v, now);
            }
    }

    void bring(int host, int v, int clock, std::vector<float>&& cells) {
        Lane& l = lane(host, v);
        l = Lane{};
        l.cells = std::move(cells);
        l.clock = clock;
        if (!l.cells.empty()) l.value = l.cells.front();
        settle(l);
        m_changes++;
    }

    std::vector<Loose> letGoOfClock(int loop) {
        std::vector<Loose> loose;
        for (int host = 0; host < Hosts; host++)
            for (int v = 0; v < Values; v++) {
                Lane& l = lane(host, v);
                if (l.cells.empty() || l.clock != loop) continue;
                if (l.writes) settle(l);
                const float stays = l.value;
                loose.push_back(Loose{ host, v, std::move(l) });
                l = Lane{};
                l.value = stays;
                m_changes++;
            }
        return loose;
    }
    void takeUp(const std::vector<Loose>& loose) {
        m_changes++;
        for (const Loose& back : loose) if (lane(back.host, back.v).cells.empty()) lane(back.host, back.v) = back.lane;
    }

    void bringLane(int host, int v, const Lane& stored, int clock) {
        Lane& l = lane(host, v);
        l = Lane{};
        l.value = stored.value;
        l.under = stored.under;
        l.cells = stored.cells;
        l.clock = clock;
        m_changes++;
    }

    HostLanes takeHost(int host) {
        m_changes++;
        for (Lane& l : m_lanes[(size_t)host]) if (l.writes) settle(l);
        return std::exchange(m_lanes[(size_t)host], m_resting);
    }
    void giveHost(int host, const HostLanes& lanes) {
        m_changes++;
        m_lanes[(size_t)host] = lanes;
    }
    AllLanes takeAll() {
        m_changes++;
        forgetUndo();
        for (HostLanes& host : m_lanes) for (Lane& l : host) if (l.writes) settle(l);
        const AllLanes was = m_lanes;
        m_lanes.fill(m_resting);
        return was;
    }
    void giveAll(const AllLanes& lanes) {
        m_changes++;
        forgetUndo();
        m_lanes = lanes;
    }
    HostLanes settledHost(int host) const {
        HostLanes lanes = m_lanes[(size_t)host];
        for (Lane& l : lanes) if (l.writes) settle(l);
        return lanes;
    }
    const AllLanes& all() const { return m_lanes; }
    bool allRest() const { return std::all_of(m_lanes.begin(), m_lanes.end(), [this](const HostLanes& host) { return host == m_resting; }); }
    bool anyRepeats() const { return std::any_of(m_lanes.begin(), m_lanes.end(), [](const HostLanes& host) { return std::any_of(host.begin(), host.end(), [](const Lane& l) { return !l.cells.empty(); }); }); }

    bool takeUndoable() { return std::exchange(m_undoIsNew, false); }
    bool canUndo() const { return !m_undo.empty(); }
    template <class Apply>
    void undo(Apply&& apply) {
        m_changes++;
        for (Loose& b : m_undo) {
            Lane& l = lane(b.host, b.v) = std::move(b.lane);
            apply(b.host, b.v, l.value);
        }
        forgetUndo();
    }
    void forgetUndo() {
        m_undo.clear();
        m_undoIsNew = false;
    }
    void forgetUndoOf(int host) {
        m_undo.erase(std::remove_if(m_undo.begin(), m_undo.end(), [host](const Loose& b) { return b.host == host; }), m_undo.end());
        if (m_undo.empty()) m_undoIsNew = false;
    }

private:
    struct Stand {
        bool known = false;
        double place = 0.0;
        double beats = 0.0;
        double perMicro = 0.0;
        int64_t atMicros = 0;
    };

    static double forward(double from, double to) {
        const double d = std::fmod(to - from, 1.0);
        return d < 0.0 ? d + 1.0 : d;
    }
    static int distance(int from, int to, int count) { return ((to - from) % count + count) % count; }
    static double placeAt(const Stand& s, int64_t atMicros) {
        const int64_t since = std::clamp(atMicros - s.atMicros, -kFurthestGuessMicros, kFurthestGuessMicros);
        return forward(0.0, s.place + s.perMicro * (double)since);
    }
    static int cellOf(const Lane& l, double place) { return std::min((int)(place * (double)l.cells.size()), (int)l.cells.size() - 1); }

    static float valueAt(const Lane& l, double place) {
        const int count = (int)l.cells.size();
        const double at = place * (double)count;
        const int cell = std::min((int)at, count - 1);
        const float here = l.cells[(size_t)cell], next = l.cells[(size_t)((cell + 1) % count)];
        if (here < 0.0f) return l.value;
        return next < 0.0f ? here : here + (next - here) * (float)(at - (double)cell);
    }

    static void write(Lane& l, int here, bool handRests) {
        const int count = (int)l.cells.size(), ahead = distance(l.lastCell, here, count);
        if (ahead <= count / 2)
            for (int i = 1; i <= ahead; i++) {
                float& cell = l.cells[(size_t)((l.lastCell + i) % count)];
                if (cell >= 0.0f && handRests) { settle(l); return; }
                cell = l.value;
            }
        l.lastCell = here;
    }

    static void settle(Lane& l) {
        l.writes = false;
        const auto written = std::find_if(l.cells.begin(), l.cells.end(), [](float c) { return c >= 0.0f; });
        if (written == l.cells.end()) { l.cells.clear(); return; }
        const size_t count = l.cells.size(), first = (size_t)(written - l.cells.begin());
        for (size_t i = 1; i < count; i++) {
            float& cell = l.cells[(first + i) % count];
            if (cell < 0.0f) cell = l.cells[(first + i - 1) % count];
        }
        const auto [low, high] = std::minmax_element(l.cells.begin(), l.cells.end());
        if (*high - *low >= kSameValue) return;
        l.value = *low;
        l.cells.clear();
    }

    void remember(int host, int v, int64_t atMicros, bool begins) {
        const bool known = std::any_of(m_undo.begin(), m_undo.end(), [&](const Loose& b) { return b.host == host && b.v == v; });
        const bool sameGesture = atMicros - m_gestureMicros <= kSameGestureMicros;
        m_gestureMicros = atMicros;
        if (!begins || (known && sameGesture)) return;
        if (!sameGesture || known) m_undo.clear();
        Lane before = lane(host, v);
        if (before.writes) settle(before);
        m_undo.push_back(Loose{ host, v, std::move(before) });
        m_undoIsNew = true;
    }

    Lane& lane(int host, int v) { return m_lanes[(size_t)host][(size_t)v]; }
    const Lane& lane(int host, int v) const { return m_lanes[(size_t)host][(size_t)v]; }

    HostLanes m_resting;
    AllLanes m_lanes;
    std::array<Stand, (size_t)Loops> m_loops;
    std::vector<Loose> m_undo;
    int64_t m_gestureMicros = 0;
    uint32_t m_changes = 0;
    bool m_undoIsNew = false;
};

}

#endif
