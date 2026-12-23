#ifndef ALOOP_ALSA_DEVICE_SELECT_H
#define ALOOP_ALSA_DEVICE_SELECT_H

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace aloop {

inline std::string& ko2DeviceMatchConfig() {
    static std::string match;
    return match;
}

inline std::string& audioDeviceConfig() {
    static std::string device = "hw:UAC2Gadget,0";
    return device;
}

struct InstrumentNames {
    std::string device;
    std::string match;
};

inline InstrumentNames& instrumentNamesConfig() {
    static InstrumentNames names;
    return names;
}

constexpr const char* kKeyboardsWithAudio = "SMK-37,SMK37,SMK-420,SMK420,Felucca,Melodee";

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
    static const std::string kCardKey = "CARD=";
    if (rest.compare(0, kCardKey.size(), kCardKey) == 0) rest = rest.substr(kCardKey.size());
    size_t comma = rest.find(',');
    return comma == std::string::npos ? rest : rest.substr(0, comma);
}

inline int cardIndexOfDevice(const std::string& dev, const std::string& procRoot = "/proc/asound") {
    const std::string id = cardIdOfDevice(dev);
    if (id.empty()) return -1;
    if (id.find_first_not_of("0123456789") == std::string::npos) return std::stoi(id);
    for (int i = 0; i < 32; i++)
        if (readFirstLine(procRoot + "/card" + std::to_string(i) + "/id") == id) return i;
    return -1;
}

inline bool isFullSpeedUsbDevice(const std::string& dev, const std::string& procRoot = "/proc/asound") {
    const int index = cardIndexOfDevice(dev, procRoot);
    if (index < 0) return false;
    std::ifstream cards(procRoot + "/cards");
    std::string line;
    bool inCard = false;
    while (std::getline(cards, line)) {
        std::istringstream iss(line);
        int i = -1;
        iss >> i;
        if (!iss.fail()) { inCard = i == index; continue; }
        if (inCard && (line.find(", full speed") != std::string::npos || line.find(", low speed") != std::string::npos)) return true;
    }
    return false;
}

inline int instrumentBufferPeriods(const std::string& dev, const std::string& procRoot = "/proc/asound") {
    return isFullSpeedUsbDevice(dev, procRoot) ? 3 : 2;
}

constexpr int kKo2RingFrames = 1024;

inline int instrumentPeriodFrames(bool ko2, int ko2Frames, int blockSize) {
    return ko2 && ko2Frames > 0 ? ko2Frames : blockSize;
}

inline int instrumentFirstPeriods(bool ko2, int ko2Frames, const std::string& dev, const std::string& procRoot = "/proc/asound") {
    return ko2 && ko2Frames > 0 ? std::max(2, kKo2RingFrames / ko2Frames) : instrumentBufferPeriods(dev, procRoot);
}

inline bool lineNamesAny(const std::string& line, const std::string& names) {
    std::istringstream each(names);
    std::string name;
    while (std::getline(each, name, ','))
        if (!name.empty() && line.find(name) != std::string::npos) return true;
    return false;
}

inline bool isUnnamedKeyboard(const std::string& cardLine, int index, const InstrumentNames& names, const std::string& procRoot) {
    return lineNamesAny(cardLine, kKeyboardsWithAudio) && !lineNamesAny(cardLine, names.match) && cardIndexOfDevice(names.device, procRoot) != index;
}

inline int cardIndexNamed(const std::string& name, const std::string& procRoot = "/proc/asound") {
    if (name.empty()) return -1;
    std::ifstream cards(procRoot + "/cards");
    std::string line;
    while (std::getline(cards, line)) {
        std::istringstream iss(line);
        int index = -1;
        iss >> index;
        if (iss.fail() || index < 0) continue;
        if (lineNamesAny(line, name)) return index;
    }
    return -1;
}

inline bool ko2Present(const std::string& ko2Match, const std::string& procRoot = "/proc/asound") {
    return cardIndexNamed(ko2Match, procRoot) >= 0;
}

inline bool deviceIsKo2(const std::string& dev, const std::string& ko2Match, const std::string& procRoot = "/proc/asound") {
    const int index = cardIndexOfDevice(dev, procRoot);
    return index >= 0 && index == cardIndexNamed(ko2Match, procRoot);
}

inline bool isFullDuplexCard(int index, const std::string& procRoot = "/proc/asound") {
    const std::string dir = procRoot + "/card" + std::to_string(index);
    return pathExists(dir + "/pcm0c/info") && pathExists(dir + "/pcm0p/info");
}

inline std::vector<int> audioInterfaceCards(const std::string& excludeDevice, const std::string& procRoot = "/proc/asound",
                                            const InstrumentNames& names = instrumentNamesConfig()) {
    std::vector<int> out;
    std::ifstream cards(procRoot + "/cards");
    const std::string excludeId = cardIdOfDevice(excludeDevice);
    std::string line;
    while (std::getline(cards, line)) {
        std::istringstream iss(line);
        int index = -1;
        iss >> index;
        if (iss.fail() || index < 0) continue;
        if (isUnnamedKeyboard(line, index, names, procRoot)) continue;
        const std::string dir = procRoot + "/card" + std::to_string(index);
        if (!excludeId.empty() && readFirstLine(dir + "/id") == excludeId) continue;
        if (isFullDuplexCard(index, procRoot)) out.push_back(index);
    }
    return out;
}

inline std::vector<int> pluggedAudioInterfaceCards(const std::string& excludeDevice, const std::string& procRoot = "/proc/asound",
                                                   const InstrumentNames& names = instrumentNamesConfig()) {
    std::vector<int> out;
    for (int card : audioInterfaceCards(excludeDevice, procRoot, names))
        if (pathExists(procRoot + "/card" + std::to_string(card) + "/usbid")) out.push_back(card);
    return out;
}

inline bool ko2IsSoleAudioInterface(const std::string& ko2Match, const std::string& excludeDevice,
                                    const std::string& procRoot = "/proc/asound") {
    const int ko2 = cardIndexNamed(ko2Match, procRoot);
    if (ko2 < 0) return false;
    const std::vector<int> plugged = pluggedAudioInterfaceCards(excludeDevice, procRoot);
    return plugged.size() == 1 && plugged[0] == ko2;
}

inline std::string resolveInstrumentDeviceSkipping(const std::string& configured, const std::string& matchName,
                                                   const std::string& excludeDevice, const std::string& skipName,
                                                   bool logMiss, const std::string& procRoot = "/proc/asound") {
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
        if (lineNamesAny(line, skipName)) continue;
        if (isUnnamedKeyboard(line, index, { configured, matchName }, procRoot)) continue;
        if (matched < 0 && lineNamesAny(line, matchName)) matched = index;
        const std::string dir = procRoot + "/card" + std::to_string(index);
        if (!excludeId.empty() && readFirstLine(dir + "/id") == excludeId) continue;
        if (!isFullDuplexCard(index, procRoot)) continue;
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

inline std::string resolveInstrumentDevice(const std::string& configured, const std::string& matchName,
                                           const std::string& excludeDevice, bool logMiss,
                                           const std::string& procRoot = "/proc/asound") {
    return resolveInstrumentDeviceSkipping(configured, matchName, excludeDevice, "", logMiss, procRoot);
}

inline std::string selectAudioInterface(const std::string& configured, const std::string& instrumentMatch,
                                        const std::string& ko2Match, const std::string& excludeDevice,
                                        bool logMiss, const std::string& procRoot = "/proc/asound") {
    const InstrumentNames names{ configured, instrumentMatch };
    const std::vector<int> audio = audioInterfaceCards(excludeDevice, procRoot, names);
    const std::vector<int> plugged = pluggedAudioInterfaceCards(excludeDevice, procRoot, names);
    const int ko2 = cardIndexNamed(ko2Match, procRoot);
    bool otherAudio = false;
    for (int card : plugged)
        if (card != ko2) otherAudio = true;
    const int named = cardIndexOfDevice(configured, procRoot);
    if (named >= 0 && std::find(audio.begin(), audio.end(), named) != audio.end()) {
        if (named != ko2 || !otherAudio) {
            if (logMiss) fprintf(stderr, "[audio] instrument_device %s is present -- used, overriding auto selection\n", configured.c_str());
            return configured;
        }
        if (logMiss) fprintf(stderr, "[audio] instrument_device %s is the KO2 while another audio interface is plugged in -- skipped (KO2 rule)\n", configured.c_str());
    }
    if (plugged.size() == 1 && plugged[0] == ko2)
        return resolveInstrumentDevice(configured, ko2Match, excludeDevice, logMiss, procRoot);
    return resolveInstrumentDeviceSkipping(configured, instrumentMatch, excludeDevice, ko2Match, logMiss, procRoot);
}

inline bool namesCardIndex(const std::string& dev) {
    const size_t colon = dev.find(':');
    if (colon == std::string::npos) return false;
    const std::string rest = dev.substr(colon + 1);
    const std::string card = rest.substr(0, rest.find(','));
    return !card.empty() && card.find_first_not_of("0123456789") == std::string::npos;
}

inline bool rejectCardIndexConfig(std::string& dev, const char* key, const std::string& fallback, const char* note, FILE* log) {
    if (!namesCardIndex(dev)) return false;
    fprintf(log, "[config] %s=%s names a card by index, which moves when devices are plugged in: ignored (%s)\n",
            key, dev.c_str(), note);
    dev = fallback;
    return true;
}

inline std::string cleanMatchValue(const char* raw) {
    std::string m(raw);
    size_t hashPos = m.find('#');
    if (hashPos != std::string::npos) m.erase(hashPos);
    while (!m.empty() && (m.back() == ' ' || m.back() == '\t')) m.pop_back();
    return m;
}

}

#endif
