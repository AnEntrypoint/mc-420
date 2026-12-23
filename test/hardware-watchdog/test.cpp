#include "../../src/control/hardware_watchdog.h"

#include <cstdio>

namespace {

int failures = 0;

void expect(const char* what, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++failures;
}

double fedUntil(double controlStops, double audioStarts, double audioStops, double seconds) {
    aloop::EngineHealth health;
    uint64_t control = 0;
    uint64_t audio = 0;
    for (double t = 0.0; t < seconds; t += 1.0) {
        if (t < controlStops) ++control;
        if (t >= audioStarts && t < audioStops) ++audio;
        if (!health.alive(t, control, audio)) return t;
    }
    return seconds;
}

double restartAfter(double audioStarts, double audioStops, double seconds) {
    aloop::EngineHealth health;
    uint64_t audio = 0;
    const double step = aloop::kHealthPollMillis / 1000.0;
    for (double t = 0.0; t < seconds; t += step) {
        if (t >= audioStarts && t < audioStops) ++audio;
        if (health.audioStalledPastRestart(t, audio)) return t;
    }
    return seconds;
}

}

int main() {
    const double hour = 3600.0;
    expect("a running engine is fed for the hour", fedUntil(hour, 5.0, hour, hour) == hour);
    expect("an engine with no interface yet is fed", fedUntil(hour, hour, hour, hour) == hour);
    const double controlHung = fedUntil(100.0, 5.0, hour, hour);
    expect("a hung control loop is starved after the stall limit", controlHung > 100.0 && controlHung <= 100.0 + aloop::kWatchdogStallSeconds);
    const double audioHung = fedUntil(hour, 5.0, 200.0, hour);
    expect("a hung audio thread is starved after the stall limit", audioHung > 200.0 && audioHung <= 200.0 + aloop::kWatchdogStallSeconds);
    const double neverStarted = fedUntil(0.0, hour, hour, hour);
    expect("an engine that never reaches its control loop is starved after the start limit", neverStarted == aloop::kWatchdogStartSeconds);
    expect("a running audio thread is never restarted", restartAfter(5.0, hour, hour) == hour);
    expect("an audio thread waiting for its first interface is never restarted", restartAfter(hour, hour, hour) == hour);
    const double audioStalled = restartAfter(5.0, 200.0, hour);
    expect("an audio thread stalled past the restart limit ends the process within one poll of it",
           audioStalled >= 200.0 - aloop::kHealthPollMillis / 1000.0 + aloop::kProcessRestartStallSeconds &&
           audioStalled <= 200.0 + aloop::kProcessRestartStallSeconds + aloop::kHealthPollMillis / 1000.0 + 1e-9);
    expect("the process restart comes long before the board reset", aloop::kProcessRestartStallSeconds + aloop::kHealthPollMillis / 1000.0 < aloop::kWatchdogStallSeconds);
    aloop::HardwareWatchdog watchdog;
    watchdog.start("/dev/null");
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const auto stopAsked = std::chrono::steady_clock::now();
    watchdog.stopCleanly();
    expect("switching off does not wait for the next health poll", std::chrono::steady_clock::now() - stopAsked < std::chrono::milliseconds(aloop::kHealthPollMillis / 4));
    std::printf(failures ? "hardware-watchdog: FAIL\n" : "hardware-watchdog: PASS\n");
    return failures ? 1 : 0;
}
