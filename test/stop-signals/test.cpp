#include "control_loop.h"
#include "stop_signals.h"

#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>

namespace {

int failures = 0;
std::atomic<int> handled{0};
void countHandled(int) { handled.fetch_add(1); }

void check(bool ok, const char* what, double value) {
    std::printf("%s %s (%.3f)\n", ok ? "PASS" : "FAIL", what, value);
    if (!ok) failures++;
}

double milliseconds() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

constexpr int64_t kTickMicros = 2000000;

double loopEndsAfterStop(const aloop::StopSignals& stop, int signalNumber, int sentAfterMs) {
    std::atomic<bool> run{true};
    aloop::ControlLoop control(kTickMicros);
    int ticks = 0;
    control.onTick([&](uint64_t) { if (++ticks == 3) run.store(false); });
    control.onReadable(stop.fd(), [&] { stop.takeIn(); run.store(false); });
    double sentAt = milliseconds();
    if (sentAfterMs == 0) kill(getpid(), signalNumber);
    std::thread sender([&] {
        if (sentAfterMs == 0) return;
        std::this_thread::sleep_for(std::chrono::milliseconds(sentAfterMs));
        sentAt = milliseconds();
        kill(getpid(), signalNumber);
    });
    control.runWhile(run);
    const double ended = milliseconds();
    sender.join();
    return ended - sentAt;
}

}

int main() {
    const aloop::StopSignals stop(countHandled);
    std::atomic<bool> othersRun{true};
    std::vector<std::thread> others;
    for (int i = 0; i < 6; i++) others.emplace_back([&] { while (othersRun.load()) std::this_thread::sleep_for(std::chrono::milliseconds(3)); });

    double took = loopEndsAfterStop(stop, SIGTERM, 0);
    check(took < 200.0, "a stop sent before the loop runs ends it at its first pass, ms", took);
    took = loopEndsAfterStop(stop, SIGTERM, 60);
    check(took < 200.0, "SIGTERM wakes the waiting loop, ms", took);
    took = loopEndsAfterStop(stop, SIGINT, 60);
    check(took < 200.0, "SIGINT wakes the waiting loop, ms", took);
    check(handled.load() == 0, "no other thread takes the signal", handled.load());

    othersRun.store(false);
    for (std::thread& t : others) t.join();
    std::printf("stop-signals: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
