#include "../../src/control/clock_follower.h"
#include "../../src/link/loop_steering.h"

#include <cstdio>
#include <functional>
#include <vector>

using aloop::ClockFollower;
using aloop::ClockTimeline;

namespace {

struct Pulse { int64_t at; bool restart; };

struct Session {
    std::function<ClockTimeline(int64_t)> line;
    std::function<int64_t(int64_t)> wake = [](int64_t t) { return t; };
    int fullEvery = 0;

    std::vector<Pulse> run(int64_t micros) const {
        ClockFollower f;
        std::vector<Pulse> out;
        int64_t now = 0, tries = 0;
        while (now < micros) {
            const int64_t at = f.deadline(line(now), now);
            if (at > now) { now = wake(std::min(at, now + 20000)); continue; }
            if (fullEvery && ++tries % fullEvery == 0) { now += 1000; continue; }
            const ClockFollower::Send what = f.due();
            f.sent(what, now);
            out.push_back({now, what == ClockFollower::Send::RestartAndTick});
        }
        return out;
    }
};

ClockTimeline steady(double bpm, double beat0, double loop) {
    ClockTimeline l;
    l.valid = true;
    l.beat = beat0;
    l.bpm = bpm;
    l.loopBeats = loop;
    return l;
}

struct Verdict { double worstBeats; double shortest; double longest; int restarts; };

Verdict judge(const std::vector<Pulse>& p, const Session& s, int64_t from) {
    Verdict v{0.0, 1e9, 0.0, 0};
    long pos = 0;
    bool playing = false;
    for (size_t i = 0; i < p.size(); i++) {
        if (p[i].restart) { pos = 0; playing = true; v.restarts++; }
        else pos++;
        if (p[i].at < from) continue;
        const ClockTimeline l = s.line(p[i].at);
        const double top = (double)aloop::restartPulses(l.loopBeats);
        double e = std::fmod(l.pulseAt(p[i].at) - (double)pos + top * 0.5, top);
        if (e < 0.0) e += top;
        e = std::fabs(e - top * 0.5) / aloop::kClockPulsesPerBeat;
        if (playing && e > v.worstBeats) v.worstBeats = e;
        const double gap = (double)(p[i].at - p[i - 1].at) / l.pulseMicros();
        v.shortest = std::min(v.shortest, gap);
        v.longest = std::max(v.longest, gap);
    }
    return v;
}

int failures = 0;
void check(const char* name, bool ok, const Verdict& v) {
    printf("clock-follower: %-58s worst %.4f beats, intervals %.2f..%.2f, restarts %d: %s\n", name, v.worstBeats, v.shortest, v.longest, v.restarts, ok ? "ok" : "FAIL");
    if (!ok) failures++;
}

}

int main() {
    constexpr int64_t kSecond = 1000000, kHour = 3600 * kSecond;
    {
        Session s{[](int64_t) { return steady(120.161, 3.3, 4); }};
        const Verdict v = judge(s.run(kHour), s, 10 * kSecond);
        check("an hour at 120.161 bpm stays on every pulse", v.worstBeats < 0.001 && v.restarts == 1 && v.shortest > 0.99 && v.longest < 1.01, v);
    }
    {
        Session s{[](int64_t) { return steady(120, 0.5, 4); }};
        s.wake = [](int64_t t) { return t / (10 * kSecond) != (t + 180000) / (10 * kSecond) ? t + 180000 : t; };
        const auto p = s.run(600 * kSecond);
        const Verdict all = judge(p, s, 20 * kSecond);
        std::vector<Pulse> settled;
        double worstSettled = 0.0;
        long pos = 0;
        for (const Pulse& x : p) {
            pos = x.restart ? 0 : pos + 1;
            if (x.at % (10 * kSecond) < 5 * kSecond || x.at % (10 * kSecond) > 9 * kSecond || x.at < 20 * kSecond) continue;
            double e = std::fabs(std::remainder(s.line(x.at).pulseAt(x.at) - (double)pos, 96.0)) / 24.0;
            worstSettled = std::max(worstSettled, e);
        }
        check("a 180 ms stall every 10 s: no burst, no restart, recovered", all.shortest > 0.66 && all.restarts == 1 && worstSettled < 0.001, all);
    }
    {
        Session s{[](int64_t t) { return t < 60 * kSecond ? steady(120, 7.0, 16) : steady(97, 7.0 - 60.0 * 97 / 60.0 + 5.37, 3); }};
        const Verdict v = judge(s.run(120 * kSecond), s, 60 * kSecond + 8 * kSecond);
        check("a new first loop re-times it on a loop top", v.worstBeats < 0.001 && v.restarts == 2, v);
    }
    {
        Session s{[](int64_t t) { ClockTimeline l = steady(120, 0.0, 4); l.beat = t < 30 * kSecond ? 0.0 : -0.4; return l; }};
        const auto p = s.run(60 * kSecond);
        const Verdict v = judge(p, s, 35 * kSecond), all = judge(p, s, 5 * kSecond);
        check("a small step back slows it down, never repeats a position", v.worstBeats < 0.001 && all.restarts == 1 && all.longest < 1.51, all);
    }
    {
        Session s{[](int64_t) { return steady(120, 0.0, 4); }};
        s.fullEvery = 37;
        const Verdict v = judge(s.run(300 * kSecond), s, 5 * kSecond);
        check("a full port delays a pulse and loses none", v.worstBeats < 0.05 && v.restarts == 1, v);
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
