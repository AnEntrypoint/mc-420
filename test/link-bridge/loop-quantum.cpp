#include "link/link_bridge.h"

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <ctime>
#include <initializer_list>

namespace {
int failures = 0;
double worstSamples = 0.0;

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

bool usable(const aloop::LinkSnapshot& s, double loopBeats) {
    return std::fabs(s.loopQuantumBeats - loopBeats) < 1e-3;
}

double loopPositionError(const aloop::LinkSnapshot& s, int64_t beatZeroMicros, double loopBeats) {
    const double read = std::fmod((double)s.loopPhaseMicroBeats / 1e6, loopBeats);
    const double due = (double)(s.captureMicros - beatZeroMicros) * 1e-6 * s.bpm / 60.0;
    return std::remainder(read - due, loopBeats);
}
}

int main() {
    aloop::LinkBridge bridge;
    bridge.start(48000.0, true);
    bridge.applyPending();
    bridge.imposeTempo(120.0);
    bridge.applyPending();

    for (const double loopBeats : {3.0, 4.0, 5.0, 12.0, 16.0, 24.0, 32.0, 64.0, 17.0}) {
        for (const double sessionAlreadyAt : {0.0, 7.25, 19.5, 41.0}) {
            bridge.setLoopPhaseQuantumBeats(aloop::kLinkQuantum);
            bridge.requestPhaseImpose(sessionAlreadyAt, monotonicMicros(), 128.0);
            bridge.applyPending();
            bridge.setLoopPhaseQuantumBeats(aloop::kLinkQuantum);
            bridge.controlTick();

            const int64_t press = monotonicMicros() - (int64_t)(loopBeats * 0.5e6);
            const int64_t beatZero = press - (int64_t)(loopBeats * 0.5e6);
            const int before = bridge.audioRead().rebaseSeq;
            bridge.requestPhaseImpose(0.0, beatZero, loopBeats);
            bridge.applyPending();
            const aloop::LinkSnapshot first = bridge.audioRead();
            const double error = loopPositionError(first, beatZero, loopBeats);
            const bool readable = usable(first, loopBeats);
            if (readable) worstSamples = std::fmax(worstSamples, std::fabs(error) * 60.0 / first.bpm * 48000.0);
            const bool ok = first.rebaseSeq == before + 1 && readable && std::fabs(error) < 0.005;
            if (!ok) {
                std::printf("FAIL %.0f-beat loop, session at %.2f: the first snapshot after the impose has quantum %.0f and is %.3f beats off\n",
                            loopBeats, sessionAlreadyAt, first.loopQuantumBeats, error);
                failures++;
            }
        }
    }
    std::printf("%s the first snapshot after a phase impose reads the loop's own place, worst %.2f samples at 48 kHz from the imposed origin\n",
                failures ? "FAIL" : "PASS", worstSamples);
    bridge.stop();
    return failures ? 1 : 0;
}
