#ifndef ALOOP_BLE_BOARD_H
#define ALOOP_BLE_BOARD_H

#include <cstdio>
#include <cstring>
#include <dirent.h>

namespace aloop {

constexpr const char* kBoardCompatiblePath = "/proc/device-tree/compatible";
constexpr const char* kBluetoothClassPath = "/sys/class/bluetooth";

inline bool kernelHasBluetoothController(const char* classPath = kBluetoothClassPath) {
    DIR* d = opendir(classPath);
    if (!d) return false;
    bool there = false;
    while (const dirent* e = readdir(d)) there = there || std::strncmp(e->d_name, "hci", 3) == 0;
    closedir(d);
    return there;
}

inline bool boardHasBluetoothMidi(const char* compatiblePath = kBoardCompatiblePath, const char* classPath = kBluetoothClassPath) {
    FILE* f = std::fopen(compatiblePath, "r");
    if (!f) return false;
    char text[512] = {};
    const size_t got = std::fread(text, 1, sizeof text - 1, f);
    std::fclose(f);
    for (size_t at = 0; at < got; at += std::strlen(text + at) + 1)
        if (std::strncmp(text + at, "raspberrypi,", 12) == 0) return true;
    return got > 0 && kernelHasBluetoothController(classPath);
}

}

#endif
