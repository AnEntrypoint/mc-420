#include "../../src/control/clock_follower.h"
#include "../../src/control/tap_tempo.h"
#include "../../src/link/loop_steering.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <vector>

using aloop::ClockFollower;
using aloop::ClockTimeline;
using Transport = aloop::ClockFollower::Transport;

namespace {

constexpr int64_t kSecond = 1000000;
constexpr double kBar = (double)aloop::kBarPulses;

struct Pulse { int64_t at; bool restart; bool stop; };

struct Session {
    std::function<ClockTimeline(int64_t)> line;
    std::function<int64_t(int64_t)> wake = [](int64_t t) { return t; };
    std::function<int64_t(int64_t)> lead = [](int64_t) { return (int64_t)0; };
    std::function<bool(int64_t)> stopped = [](int64_t) { return false; };
    std::function<Transport(int64_t)> wanted = nullptr;
    std::function<void(ClockFollower&, int64_t)> onTheDevice = [](ClockFollower&, int64_t) {};
    int fullEvery = 0;

    std::vector<Pulse> run(int64_t micros) const {
        ClockFollower f;
        std::vector<Pulse> out;
        int64_t now = 0, tries = 0;
        while (now < micros) {
            f.setLeadMicros(lead(now));
            onTheDevice(f, now);
            const int64_t at = f.deadline(line(now), now);
            if (at > now) { now = wake(std::min(at, now + 20000)); continue; }
            if (fullEvery && ++tries % fullEvery == 0) { now += 1000; continue; }
            const ClockFollower::Send what = wanted ? f.due(wanted(now)) : f.due(stopped(now));
            f.sent(what, now);
            out.push_back({now, what == ClockFollower::Send::RestartAndTick, what == ClockFollower::Send::StopAndTick});
        }
        return out;
    }
};

ClockTimeline steady(double bpm, double beat0) {
    ClockTimeline l;
    l.valid = true;
    l.beat = beat0;
    l.bpm = bpm;
    return l;
}

ClockTimeline pressedAt(int64_t pressMicros, double loopBeats, double bpm) {
    ClockTimeline l = steady(bpm, loopBeats);
    l.atMicros = pressMicros;
    return l;
}

struct Verdict { double worstBeats; double shortest; double longest; int restarts; };

double barError(const ClockTimeline& l, int64_t at, long pos) {
    return std::remainder(l.pulseAt(at) - (double)pos, kBar);
}

ClockTimeline loopOf(int64_t topMicros, double beatOfTop, double loopBeats, double bpm, int gridSeq) {
    ClockTimeline l = pressedAt(topMicros, beatOfTop, bpm);
    l.loopBeats = loopBeats;
    l.gridSeq = gridSeq;
    return l;
}

ClockTimeline withoutLoops(ClockTimeline l) { l.loopBeats = 0.0; return l; }

int stopsIn(const std::vector<Pulse>& p) { return (int)std::count_if(p.begin(), p.end(), [](const Pulse& x) { return x.stop; }); }

Verdict judge(const std::vector<Pulse>& p, const Session& s, int64_t from) {
    Verdict v{0.0, 1e9, 0.0, 0};
    long pos = 0;
    bool playing = false;
    for (size_t i = 0; i < p.size(); i++) {
        if (p[i].restart) { pos = 0; playing = true; v.restarts++; }
        else pos++;
        if (p[i].at < from || i == 0) continue;
        const ClockTimeline l = s.line(p[i].at);
        const double e = std::fabs(barError(l, p[i].at, pos)) / aloop::kClockPulsesPerBeat;
        if (playing && e > v.worstBeats) v.worstBeats = e;
        const double gap = (double)(p[i].at - p[i - 1].at) / l.pulseMicros();
        v.shortest = std::min(v.shortest, gap);
        v.longest = std::max(v.longest, gap);
    }
    return v;
}

std::vector<int64_t> restartTimes(const std::vector<Pulse>& p) {
    std::vector<int64_t> at;
    for (const Pulse& x : p) if (x.restart) at.push_back(x.at);
    return at;
}

bool onLinkBar(const ClockTimeline& l, int64_t at) {
    return std::fabs(std::remainder(l.pulseAt(at), kBar)) < 0.05;
}

int failures = 0;
void check(const char* name, bool ok, const Verdict& v) {
    printf("clock-follower: %-62s worst %.4f beats, intervals %.2f..%.2f, restarts %d: %s\n", name, v.worstBeats, v.shortest, v.longest, v.restarts, ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

void expect(const char* name, bool ok) {
    printf("clock-follower: %s: %s\n", name, ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

}

int main() {
    constexpr int64_t kHour = 3600 * kSecond;
    {
        Session s{[](int64_t) { return steady(120.161, 3.3); }};
        const Verdict v = judge(s.run(kHour), s, 10 * kSecond);
        check("an hour at 120.161 bpm stays on every pulse", v.worstBeats < 0.001 && v.restarts == 1 && v.shortest > 0.99 && v.longest < 1.01, v);
    }
    {
        Session s{[](int64_t) { return steady(120, 0.5); }};
        s.wake = [](int64_t t) { return t / (10 * kSecond) != (t + 180000) / (10 * kSecond) ? t + 180000 : t; };
        const auto p = s.run(600 * kSecond);
        const Verdict all = judge(p, s, 20 * kSecond);
        double worstSettled = 0.0;
        long pos = 0;
        for (const Pulse& x : p) {
            pos = x.restart ? 0 : pos + 1;
            if (x.at % (10 * kSecond) < 5 * kSecond || x.at % (10 * kSecond) > 9 * kSecond || x.at < 20 * kSecond) continue;
            worstSettled = std::max(worstSettled, std::fabs(barError(s.line(x.at), x.at, pos)) / 24.0);
        }
        check("a 180 ms stall every 10 s: no burst, no restart, recovered", all.shortest > 0.66 && all.restarts == 1 && worstSettled < 0.001, all);
    }
    {
        double longestWait = 0.0;
        bool everyStartOnABar = true;
        for (double beat0 : {0.0, 0.01, 1.0, 2.5, 3.3, 3.99, 4.0, 117.25}) {
            Session s{[beat0](int64_t) { return steady(120, beat0); }};
            const std::vector<int64_t> starts = restartTimes(s.run(5 * kSecond));
            everyStartOnABar = everyStartOnABar && starts.size() == 1 && onLinkBar(s.line(starts[0]), starts[0]);
            if (!starts.empty()) longestWait = std::max(longestWait, (double)starts[0] / 500000.0);
        }
        printf("clock-follower: plugged in at any beat, the KO starts at most %.3f beats later\n", longestWait);
        expect("a KO plugged in mid-bar starts on the next Link bar (beat 0 mod 4), never a phrase later", everyStartOnABar && longestWait <= 4.0 + 1.0 / 24.0);
    }
    {
        const int64_t press = 40 * kSecond + 123457;
        Session s{[press](int64_t t) { return t < press ? steady(120, 7.0) : pressedAt(press, 16.0, 97.0); }};
        const auto p = s.run(70 * kSecond);
        const std::vector<int64_t> starts = restartTimes(p);
        const Verdict v = judge(p, s, press + 5 * kSecond);
        const double waitBeats = starts.size() == 2 ? (double)(starts[1] - press) * 97.0 / 60.0e6 : 99.0;
        printf("clock-follower: a new 16-beat first loop at 97 bpm: the KO restarts %.3f beats after the press\n", waitBeats);
        check("a new first loop re-times it on the next bar", v.worstBeats < 0.001 && v.restarts == 2 && waitBeats <= 4.0 + 1.0 / 24.0 && onLinkBar(s.line(starts[1]), starts[1]), v);
    }
    {
        const int64_t press = 40 * kSecond + 77777;
        Session s{[press](int64_t t) { return t < press ? steady(120, 7.0) : pressedAt(press, 3.0, 97.0); }};
        const auto p = s.run(70 * kSecond);
        const std::vector<int64_t> starts = restartTimes(p);
        const Verdict v = judge(p, s, press + 5 * kSecond);
        const double waitBeats = starts.size() == 2 ? (double)(starts[1] - press) * 97.0 / 60.0e6 : 99.0;
        printf("clock-follower: a new 3-beat first loop at 97 bpm: the KO restarts %.3f beats after the press\n", waitBeats);
        check("a new 3-beat first loop starts it on the next bar, not on beat 12", v.worstBeats < 0.001 && v.restarts == 2 && waitBeats <= 1.0 + 1.0 / 24.0 && onLinkBar(s.line(starts[1]), starts[1]), v);
    }
    {
        const int64_t press = 45 * kSecond + 55555;
        Session s{[press](int64_t t) { return t < press ? steady(120, 2.0) : pressedAt(press, 8.0, 120.0); }};
        const auto p = s.run(70 * kSecond);
        const std::vector<int64_t> starts = restartTimes(p);
        const Verdict cleared = judge(std::vector<Pulse>(p.begin(), std::find_if(p.begin(), p.end(), [press](const Pulse& x) { return x.at >= press; })), s, 5 * kSecond);
        const Verdict after = judge(p, s, press + 3 * kSecond);
        const double waitBeats = starts.size() == 2 ? (double)(starts[1] - press) / 500000.0 : 99.0;
        printf("clock-follower: a new 8-beat loop at %.3f s after a clear-all restarts the KO %.3f beats later\n", press / 1e6, waitBeats);
        check("a clear-all leaves the Link beat, so the KO keeps playing", cleared.restarts == 1 && cleared.worstBeats < 0.001, cleared);
        check("the first loop after a clear-all starts it on the next bar", after.restarts == 2 && after.worstBeats < 0.001 && waitBeats <= 4.0 + 1.0 / 24.0, after);
    }
    {
        Session s{[](int64_t t) { ClockTimeline l = steady(120, 0.0); l.beat = t < 30 * kSecond ? 0.0 : -0.4; return l; }};
        const auto p = s.run(60 * kSecond);
        const Verdict v = judge(p, s, 35 * kSecond), all = judge(p, s, 5 * kSecond);
        check("a small step back slows it down, never repeats a position", v.worstBeats < 0.001 && all.restarts == 1 && all.longest < 1.51, all);
    }
    {
        Session s{[](int64_t) { return steady(120, 0.0); }};
        s.fullEvery = 37;
        const Verdict v = judge(s.run(300 * kSecond), s, 5 * kSecond);
        check("a full port delays a pulse and loses none", v.worstBeats < 0.05 && v.restarts == 1, v);
    }
    {
        Session s{[](int64_t) { return steady(120, 0.0); }};
        s.lead = [](int64_t t) { return t < 20 * kSecond ? (int64_t)0 : t < 40 * kSecond ? (int64_t)10000 : (int64_t)-15000; };
        const auto p = s.run(60 * kSecond);
        const Verdict all = judge(p, s, 5 * kSecond);
        double worstLead = 0.0, worstDelay = 0.0;
        long pos = 0;
        for (const Pulse& x : p) {
            pos = x.restart ? 0 : pos + 1;
            const ClockTimeline l = s.line(x.at);
            const double sentEarlyMicros = -barError(l, x.at, pos) * l.pulseMicros();
            if (x.at > 21 * kSecond && x.at < 40 * kSecond) worstLead = std::max(worstLead, std::fabs(sentEarlyMicros - 10000.0));
            if (x.at > 41 * kSecond) worstDelay = std::max(worstDelay, std::fabs(sentEarlyMicros + 15000.0));
        }
        printf("clock-follower: a 10 ms lead, then a 15 ms delay, held to within %.1f and %.1f us\n", worstLead, worstDelay);
        check("a lead step stays inside the 2/3..3/2 clamp and settles", all.shortest > 0.66 && all.longest < 1.51 && all.restarts == 1 && worstLead < 2.0 && worstDelay < 2.0, all);
    }
    {
        Session s{[](int64_t) { return steady(120, 0.0); }};
        s.stopped = [](int64_t t) { return t > 10 * kSecond && t < 21 * kSecond; };
        const auto p = s.run(40 * kSecond);
        int stops = 0;
        int64_t stoppedAt = 0;
        for (const Pulse& x : p) if (x.stop) { stops++; stoppedAt = x.at; }
        const std::vector<int64_t> starts = restartTimes(p);
        const Verdict v = judge(p, s, 25 * kSecond);
        check("a stopped KO gets one stop within a pulse, keeps its clock, and starts on the next bar", stops == 1 && stoppedAt - 10 * kSecond < 21000
              && starts.size() == 2 && starts[1] > 21 * kSecond && starts[1] <= 23 * kSecond && onLinkBar(s.line(starts[1]), starts[1]) && v.longest < 1.51 && v.worstBeats < 0.001, v);
    }
    {
        Session s{[](int64_t) { return steady(120, 0.0); }};
        s.stopped = [](int64_t t) { return t < 5 * kSecond; };
        const auto p = s.run(20 * kSecond);
        int stops = 0;
        for (const Pulse& x : p) if (x.stop) stops++;
        const Verdict v = judge(p, s, 10 * kSecond);
        check("a KO plugged in while the receivers are stopped is told to stop once, then starts on a bar", stops == 1 && p.front().stop && v.restarts == 1 && v.worstBeats < 0.001, v);
    }
    const auto withLoops = [](int64_t) { return Transport::WithTheFirstLoop; };
    for (const int64_t heldUp : {(int64_t)12500, (int64_t)30000}) {
        const int64_t press = 20 * kSecond + 33333, seen = press + heldUp;
        Session s{[=](int64_t t) { return t < seen ? steady(120, 7.3) : loopOf(press, 16.0, 16.0, 97.0, 1); }};
        s.wanted = withLoops;
        s.lead = [](int64_t) { return (int64_t)24000; };
        s.wake = [=, woken = false](int64_t t) mutable {
            if (woken || t < seen) return t;
            woken = true;
            return seen;
        };
        const std::vector<int64_t> starts = restartTimes(s.run(40 * kSecond));
        expect("a grid that arrives late, up to 30 ms after the press, still starts the KO at once and not on the next bar", starts.size() == 1 && starts[0] == seen);
    }
    for (const int64_t lead : {(int64_t)0, (int64_t)24000}) {
        const int64_t seen = 20 * kSecond + 33333, heard = seen + 2900;
        const int64_t wanted = std::max(seen, heard - lead);
        int64_t latest = 0;
        int startsMissing = 0;
        for (int phase = 0; phase < 48; phase++) {
            Session s{[=](int64_t t) { return t < seen ? steady(120, 7.3 + phase / 48.0 / 24.0) : loopOf(heard, 8.0, 8.0, 104.0, 1); }};
            s.wanted = withLoops;
            s.lead = [=](int64_t) { return lead; };
            s.wake = [=, woken = false](int64_t t) mutable {
                if (woken || t < seen) return t;
                woken = true;
                return seen;
            };
            const std::vector<int64_t> starts = restartTimes(s.run(24 * kSecond));
            if (starts.size() != 1 || starts[0] < wanted) startsMissing++;
            else latest = std::max(latest, starts[0] - wanted);
        }
        printf("clock-follower: a top that is heard 2.9 ms from now, lead %lld us: the latest of 48 Starts leaves %.2f ms after it could\n", (long long)lead, (double)latest / 1000.0);
        expect("the Start of a top that is about to be heard never waits for the pulse before it", startsMissing == 0 && latest <= 1);
    }
    constexpr int kExactAfterPulses = 30;
    constexpr double kShortestInterval = 0.93;
    for (const double loopBeats : {3.0, 4.0, 16.0, 64.0}) for (const int64_t lead : {(int64_t)0, (int64_t)24000}) {
        const int64_t press = 20 * kSecond + 33333, seen = press + 2700;
        Session s{[=](int64_t t) { return t < seen ? steady(120, 7.3) : loopOf(press, loopBeats, loopBeats, 97.0, 1); }};
        s.wanted = withLoops;
        s.wake = [=, woken = false](int64_t t) mutable {
            if (woken || t < seen) return t;
            woken = true;
            return seen;
        };
        s.lead = [=](int64_t) { return lead; };
        const auto p = s.run(90 * kSecond);
        const std::vector<int64_t> starts = restartTimes(p);
        const auto first = std::find_if(p.begin(), p.end(), [](const Pulse& x) { return x.restart; });
        double worstLater = 0.0, shortest = 9.0;
        int exactFrom = 0;
        for (auto x = first; x != p.end(); ++x) {
            const int n = (int)(x - first);
            const double off = std::fabs((double)(x->at + lead - press) - n * 60e6 / 97.0 / 24.0);
            if (off > 250.0) exactFrom = n + 1;
            if (n) shortest = std::min(shortest, (double)(x->at - (x - 1)->at) / (60e6 / 97.0 / 24.0));
            if (n > kExactAfterPulses) worstLater = std::max(worstLater, off);
        }
        printf("clock-follower: %.0f-beat first loop, lead %lld us: Start %.1f ms after the press, on the grid from pulse %d, shortest interval %.2f\n", loopBeats, (long long)lead,
               starts.empty() ? -1.0 : (double)(starts[0] - press) / 1000.0, exactFrom, shortest);
        expect("one Start at the press itself, no Stop, then on the grid within a beat and a quarter", starts.size() == 1 && starts[0] == seen && stopsIn(p) == 0 && exactFrom <= kExactAfterPulses && worstLater < 250.0 && shortest > kShortestInterval && p.front().at < kSecond);
    }
    {
        const int64_t press = 5 * kSecond, plugged = 23 * kSecond + 456789;
        const ClockTimeline loops = loopOf(press, 64.0, 64.0, 97.0, 1);
        Session s{[=](int64_t t) { ClockTimeline l = loops; l.atMicros -= plugged; (void)t; return l; }};
        s.wanted = withLoops;
        s.lead = [](int64_t) { return (int64_t)24000; };
        const std::vector<int64_t> starts = restartTimes(s.run(60 * kSecond));
        expect("a KO plugged in while a 64-beat loop plays starts on the next bar, not on the loop's next top", starts.size() == 1 && starts[0] < 2600000 && onLinkBar(s.line(starts[0]), starts[0] + 24000));
    }
    {
        const int64_t press = 10 * kSecond, cleared = 30 * kSecond, undone = 33 * kSecond, again = 50 * kSecond + 4321;
        const ClockTimeline first = loopOf(press, 8.0, 8.0, 120.0, 1);
        const double beatAtUndo = first.pulseAt(undone) / 24.0;
        const ClockTimeline returned = loopOf(undone, 8.0 + std::fmod(beatAtUndo, 8.0), 8.0, 120.0, 2);
        Session s{[=](int64_t t) {
            if (t < press) return steady(120, 7.3);
            if (t < cleared) return first;
            if (t < undone) return withoutLoops(first);
            return t < 40 * kSecond ? returned : t < again ? withoutLoops(returned) : loopOf(again, 4.0, 4.0, 133.0, 3);
        }};
        s.wanted = withLoops;
        s.lead = [](int64_t) { return (int64_t)24000; };
        const auto p = s.run(80 * kSecond);
        const std::vector<int64_t> starts = restartTimes(p);
        const Verdict through = judge(std::vector<Pulse>(p.begin(), std::find_if(p.begin(), p.end(), [again](const Pulse& x) { return x.at >= again; })), s, 1000 * kSecond);
        const double off = starts.size() == 2 ? (double)(starts[1] - again) / 1000.0 : 99.0;
        int slips = 0;
        for (size_t i = 1; i < p.size(); i++) if (p[i].at > press + 5 * kSecond && p[i].at < again && std::llabs(p[i].at - p[i - 1].at - 20833) > 50) slips++;
        check("clearing the loops and undoing it leave the KO playing, not one pulse moved", through.restarts == 1 && slips == 0 && stopsIn(p) == 0, through);
        printf("clock-follower: the first loop of the next set starts it again %.3f ms after the press\n", off);
        expect("a new first loop after a clear takes the KO along at its press", starts.size() == 2 && off >= 0.0 && off < 21.0);
    }
    {
        const int64_t press = 10 * kSecond, played = 4 * kSecond;
        Session s{[=](int64_t t) { return t < press ? steady(120, 7.3) : loopOf(press, 8.0, 8.0, 97.0, 1); }};
        s.wanted = withLoops;
        s.onTheDevice = [=](ClockFollower& f, int64_t t) { if (t >= played && t < played + 20000) f.startedOnTheDevice(t); };
        const auto p = s.run(40 * kSecond);
        expect("a KO somebody started on the device gets neither Start nor Stop from the first loop", restartTimes(p).empty() && stopsIn(p) == 0 && p.size() > 1000);
        s.wanted = [](int64_t t) { return t > 20 * kSecond && t < 25 * kSecond ? Transport::Stopped : t < 25 * kSecond ? Transport::WithTheFirstLoop : Transport::OnTheNextBar; };
        const auto q = s.run(40 * kSecond);
        expect("the start/stop pad still stops and starts such a KO", stopsIn(q) == 1 && restartTimes(q).size() == 1 && onLinkBar(s.line(restartTimes(q)[0]), restartTimes(q)[0]));
    }
    {
        Session s{[](int64_t) { return steady(120, 0.5); }};
        s.wanted = [](int64_t t) { return t < 10 * kSecond ? Transport::WithTheFirstLoop : Transport::OnTheNextBar; };
        const std::vector<int64_t> starts = restartTimes(s.run(30 * kSecond));
        expect("without loops the pad starts it on the next bar", starts.size() == 1 && starts[0] > 10 * kSecond && starts[0] < 12100000 && onLinkBar(s.line(starts[0]), starts[0]));
    }
    {
        aloop::TapTempo slow, fast;
        double slowest = 0.0, fastest = 0.0;
        for (int i = 0; i < 5; i++) { slowest = slow.tap(kSecond + i * 1500000 + (i % 2 ? 9000 : 0)); fastest = fast.tap(kSecond + i * 250000 + (i % 2 ? 4000 : 0)); }
        const bool ok = std::fabs(slowest - 40.0) < 0.3 && std::fabs(fastest - 240.0) < 3.0;
        printf("clock-follower: jittery taps at the limits still set %.2f and %.2f bpm: %s\n", slowest, fastest, ok ? "ok" : "FAIL");
        if (!ok) failures++;
    }
    {
        aloop::TapTempo t;
        double bpm = 0.0;
        bool early = false;
        for (int i = 0; i < 6; i++) { bpm = t.tap(kSecond + i * 600000 + (i % 2 ? 4000 : 0)); if (i < 3 && bpm > 0.0) early = true; }
        double after = t.tap(20 * kSecond);
        for (int i = 1; i < 3; i++) after = t.tap(20 * kSecond + i * 500000);
        const double fresh = t.tap(20 * kSecond + 3 * 500000);
        const bool ok = !early && std::fabs(bpm - 100.0) < 0.3 && after == 0.0 && std::fabs(fresh - 120.0) < 0.01;
        printf("clock-follower: four steady taps set %.2f bpm, and a pause starts over at %.2f: %s\n", bpm, fresh, ok ? "ok" : "FAIL");
        if (!ok) failures++;
    }
    {
        aloop::LoopSteering steer;
        double loopAhead = 0.0, link = 0.0, worst = 0.0;
        for (int tick = 0; tick < 18000; tick++) {
            loopAhead += 0.2 * 100e-6 * 2.0;
            if (tick % 600 == 599) loopAhead -= 0.0173 * 2.0;
            link += steer.stepBeats(loopAhead - link, 4.0, 120.0);
            if (tick > 100 && tick % 600 > 100 && tick % 600 < 599) worst = std::max(worst, std::fabs(loopAhead - link) / 2.0 * 1000.0);
        }
        const bool ok = worst < 1.0;
        printf("clock-follower: Link holds loops at +100 ppm with a 17 ms slip every 2 min: worst %.3f ms once settled: %s\n", worst, ok ? "ok" : "FAIL");
        if (!ok) failures++;
    }
    printf("clock-follower: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
