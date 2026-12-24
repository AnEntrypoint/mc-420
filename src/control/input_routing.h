#ifndef ALOOP_INPUT_ROUTING_H
#define ALOOP_INPUT_ROUTING_H

#include <cstdio>
#include <string>

#include "../dsp/alsa_device_select.h"

namespace aloop {

inline bool inputsForcedRecordable(const std::string& ko2Match, const std::string& excludeDevice,
                                   const std::string& procRoot = "/proc/asound") {
    return ko2IsSoleAudioInterface(ko2Match, excludeDevice, procRoot);
}

inline bool toggledInputRecordable(bool current, bool forced) {
    return forced ? true : !current;
}

inline void loadInputModes(bool* out, int count, const bool* defaults, const std::string& ko2Match,
                           const std::string& excludeDevice, const char* modesPath,
                           const std::string& procRoot = "/proc/asound") {
    if (inputsForcedRecordable(ko2Match, excludeDevice, procRoot)) {
        for (int c = 0; c < count; c++) out[c] = true;
        return;
    }
    for (int c = 0; c < count; c++) out[c] = defaults[c];
    FILE* f = fopen(modesPath, "r");
    if (!f) return;
    char buf[8] = {0};
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    if (n < (size_t)count) return;
    for (int c = 0; c < count; c++) {
        if (buf[c] == '0') out[c] = false;
        else if (buf[c] == '1') out[c] = true;
    }
}

}

#endif
