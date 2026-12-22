#include "link/link_bridge.h"

#include <cstdio>

int main() {
    aloop::LinkBridge bridge;
    const int calls = 100000;
    double sink = 0.0;
    for (int i = 0; i < calls; i++) {
        const aloop::LinkSnapshot s = bridge.audioRead();
        sink += s.beat + s.bpm + (double)s.captureMicros;
    }
    std::printf("%d audioRead calls, sum %.1f\n", calls, sink);
    return 0;
}
