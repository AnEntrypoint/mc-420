#pragma once

#include <cstdio>
#include <cstring>

namespace aloop {

inline bool cpuIsInOrderArm() {
    FILE* f = std::fopen("/proc/cpuinfo", "r");
    if (!f) return false;
    char line[256];
    bool inOrder = false;
    while (std::fgets(line, sizeof line, f)) {
        if (std::strncmp(line, "CPU part", 8) != 0) continue;
        const char* hex = std::strstr(line, "0x");
        if (!hex) continue;
        if (std::strncmp(hex, "0xd03", 5) == 0 || std::strncmp(hex, "0xd04", 5) == 0 || std::strncmp(hex, "0xd05", 5) == 0) inOrder = true;
    }
    std::fclose(f);
    return inOrder;
}

inline int defaultSynthVoices(int cores, bool inOrderArm) {
    if (cores >= 4) return inOrderArm ? 4 : 8;
    if (cores >= 2) return inOrderArm ? 4 : 6;
    return 3;
}

}
