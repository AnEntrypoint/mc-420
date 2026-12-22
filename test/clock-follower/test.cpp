#include "../../src/control/clock_follower.h"
#include "../../src/control/tap_tempo.h"
#include "../../src/link/loop_steering.h"

#include <algorithm>
#include <cstdio>
#include <functional>
#include <vector>

using aloop::ClockFollower;
using aloop::ClockTimeline;

namespace {

constexpr int64_t kSecond = 1000000;
constexpr double kBar = (double)aloop::kBarPulses;

struct Pulse { int64_t at; bool restart; bool stop; };

struct Session {
    std::function<ClockTimeline(int64_t)> line;
    std::function<int64_t(int64_t)> wake = [](int64_t t) { return t; };
    std::function<int64_t(int64_t)> lead = [](int64_t) { return (int64_t)0; };
    std::function<bool(int64_t)> stopped = [](int64_t) { return false; };
    int fullEvery = 0;

    std::vector<Pulse> run(int64_t micros) const {
        ClockFollower f;
        std::vector<Pulse> out;
        int64_t now = 0, tries = 0;
        while (now < micros) {
            f.setLeadMicros(lead(now));
            const int64_t at = f.deadline(line(now), now);
            if (at > now) { now = wake(std::min(at, now + 20000)); continue; }
            if (fullEvery && ++tries % fullEvery == 0) { now += 1000; continue; }
            const ClockFollower::Send what = f.due(stopped(now));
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
