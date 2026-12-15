#ifndef ALOOP_CLOCK_ROUTING_H
#define ALOOP_CLOCK_ROUTING_H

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
        if (card == surfaceCard || knownController(card)) continue;
        if (!cardHasRawmidi(card, procRoot)) continue;
        out.push_back(card);
    }
    return out;
}

}

#endif
