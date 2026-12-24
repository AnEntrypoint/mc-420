#ifndef ALOOP_CLOCK_ROUTING_H
#define ALOOP_CLOCK_ROUTING_H

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <functional>
#include <string>
#include <vector>

#include "../dsp/alsa_device_select.h"

namespace aloop {

inline bool cardHasRawmidi(int card, const std::string& procRoot = "/proc/asound") {
    const std::string path = procRoot + "/card" + std::to_string(card);
    DIR* d = opendir(path.c_str());
    if (!d) return false;
    bool found = false;
    while (dirent* e = readdir(d)) {
        if (strncmp(e->d_name, "midi", 4) == 0) { found = true; break; }
    }
    closedir(d);
    return found;
}

inline std::vector<int> clockOutputCards(int ko2Card, int surfaceCard, int cardCount,
                                         const std::function<bool(int)>& knownController,
                                         const std::string& procRoot = "/proc/asound") {
    std::vector<int> out;
    if (ko2Card >= 0 && cardHasRawmidi(ko2Card, procRoot)) out.push_back(ko2Card);
    for (int card = 0; card < cardCount; card++) {
        if (card == ko2Card) continue;
        if (card == surfaceCard || !cardHasRawmidi(card, procRoot)) continue;
        if (knownController(card)) continue;
        out.push_back(card);
    }
    return out;
}

struct ClockPort {
    int card = -1;
    int subdevice = 0;
    bool operator==(const ClockPort& o) const { return card == o.card && subdevice == o.subdevice; }
};

inline bool cardIsUsb(int card, const std::string& procRoot = "/proc/asound") {
    FILE* f = fopen((procRoot + "/card" + std::to_string(card) + "/usbid").c_str(), "r");
    if (f) fclose(f);
    return f != nullptr;
}

constexpr int kOutputsUnlisted = -1;

inline int rawmidiOutputCount(int card, const std::string& procRoot = "/proc/asound") {
    FILE* f = fopen((procRoot + "/card" + std::to_string(card) + "/midi0").c_str(), "r");
    if (!f) return kOutputsUnlisted;
    int outputs = 0;
    char line[128];
    while (fgets(line, sizeof line, f)) {
        if (strncmp(line, "Output ", 7) == 0) outputs++;
    }
    fclose(f);
    return outputs;
}

inline std::vector<ClockPort> clockOutputPorts(const std::vector<int>& cards, const std::string& procRoot = "/proc/asound") {
    std::vector<ClockPort> ports;
    for (int card : cards) {
        const int listed = rawmidiOutputCount(card, procRoot);
        const int jacks = listed == kOutputsUnlisted ? 1 : cardIsUsb(card, procRoot) ? listed : std::min(listed, 1);
        for (int s = 0; s < jacks; s++) ports.push_back(ClockPort{card, s});
    }
    return ports;
}

}

#endif
