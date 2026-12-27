#ifndef ALOOP_BLE_BOARD_H
#define ALOOP_BLE_BOARD_H

#include <cstdio>
#include <cstring>

namespace aloop {

constexpr const char* kBoardCompatiblePath = "/proc/device-tree/compatible";

inline bool boardHasBluetoothMidi(const char* compatiblePath = kBoardCompatiblePath) {
    FILE* f = std::fopen(compatiblePath, "r");
    if (!f) return false;
    char text[512] = {};
    const size_t got = std::fread(text, 1, sizeof text - 1, f);
    std::fclose(f);
    for (size_t at = 0; at < got; at += std::strlen(text + at) + 1)
        if (std::strncmp(text + at, "raspberrypi,", 12) == 0) return true;
    return false;
}

}

#endif
