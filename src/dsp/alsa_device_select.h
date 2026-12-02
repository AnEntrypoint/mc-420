#ifndef ALOOP_ALSA_DEVICE_SELECT_H
#define ALOOP_ALSA_DEVICE_SELECT_H

#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>

namespace aloop {

inline std::string readFirstLine(const std::string& path) {
    std::ifstream f(path);
    std::string line;
    if (f.is_open()) std::getline(f, line);
    return line;
}

inline bool pathExists(const std::string& path) {
    std::ifstream f(path);
    return f.good();
}

inline std::string cardIdOfDevice(const std::string& dev) {
    size_t colon = dev.find(':');
    if (colon == std::string::npos) return "";
    std::string rest = dev.substr(colon + 1);
    size_t comma = rest.find(',');
    return comma == std::string::npos ? rest : rest.substr(0, comma);
}

inline std::string resolveInstrumentDevice(const std::string& configured, const std::string& matchName,
                                           const std::string& excludeDevice, bool logMiss,
                                           const std::string& procRoot = "/proc/asound") {
    std::ifstream cards(procRoot + "/cards");
    if (!cards.is_open()) return configured;
    const std::string excludeId = cardIdOfDevice(excludeDevice);
    std::string line;
    int matched = -1;
    int bestAuto = -1;
    int bestAutoScore = -1;
    while (std::getline(cards, line)) {
        std::istringstream iss(line);
        int index = -1;
        iss >> index;
        if (iss.fail() || index < 0) continue;
        if (!matchName.empty() && matched < 0 && line.find(matchName) != std::string::npos) matched = index;
        const std::string dir = procRoot + "/card" + std::to_string(index);
        if (!excludeId.empty() && readFirstLine(dir + "/id") == excludeId) continue;
        if (!pathExists(dir + "/pcm0c/info") || !pathExists(dir + "/pcm0p/info")) continue;
        int score = pathExists(dir + "/usbid") ? 2 : 1;
        if (score > bestAutoScore) { bestAutoScore = score; bestAuto = index; }
    }
    char resolved[32];
    if (matched >= 0) {
        snprintf(resolved, sizeof resolved, "hw:%d,0", matched);
        if (logMiss) fprintf(stderr, "[audio] instrument device '%s' matched card %d -> %s\n", matchName.c_str(), matched, resolved);
        return resolved;
    }
    if (bestAuto >= 0) {
        snprintf(resolved, sizeof resolved, "hw:%d,0", bestAuto);
        if (logMiss) fprintf(stderr, "[audio] instrument device auto-selected: first full-duplex %s card %d -> %s%s%s\n",
                             bestAutoScore == 2 ? "USB" : "", bestAuto, resolved,
                             matchName.empty() ? "" : " (no card matched instrument_device_match ",
                             matchName.empty() ? "" : (matchName + ")").c_str());
        return resolved;
    }
    if (logMiss) fprintf(stderr, "[audio] no full-duplex sound card found yet -- trying configured %s\n", configured.c_str());
    return configured;
}

}

#endif
