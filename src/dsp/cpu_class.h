#pragma once

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>

namespace aloop {

inline int countCpuList(const char* list) {
    int count = 0;
    const char* p = list;
    while (*p >= '0' && *p <= '9') {
        char* end = nullptr;
        long first = std::strtol(p, &end, 10);
        long last = first;
        if (*end == '-') last = std::strtol(end + 1, &end, 10);
        if (last >= first) count += (int)(last - first + 1);
        if (*end != ',') break;
        p = end + 1;
    }
    return count;
}

inline int configuredCpuCount() {
    if (FILE* f = std::fopen("/sys/devices/system/cpu/present", "r")) {
        char line[256] = {0};
        const int count = std::fgets(line, sizeof line, f) ? countCpuList(line) : 0;
        std::fclose(f);
        if (count > 0) return count;
    }
    const long conf = sysconf(_SC_NPROCESSORS_CONF);
    return conf > 0 ? (int)conf : 1;
}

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
