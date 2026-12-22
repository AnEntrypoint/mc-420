#ifndef ALOOP_AUDIO_SETUP_H
#define ALOOP_AUDIO_SETUP_H

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "alsa_device_select.h"

namespace aloop {

inline const std::string& procAsoundRoot() {
    static const std::string root = [] {
        const char* configured = std::getenv("ALOOP_PROC_ROOT");
        return std::string(configured && *configured ? configured : "/proc/asound");
    }();
    return root;
}

constexpr int kPcmDevicesScanned = 8;
constexpr char kSplitDeviceSeparator = '|';

struct CardStreams {
    bool capture = false;
    bool playback = false;
    int captureDevice = -1;
    int playbackDevice = -1;
};

inline CardStreams cardStreamsOf(int cardIndex, const std::string& procRoot = procAsoundRoot()) {
    CardStreams s;
    if (cardIndex < 0) return s;
    const std::string pcm = procRoot + "/card" + std::to_string(cardIndex) + "/pcm";
    for (int d = 0; d < kPcmDevicesScanned; d++) {
        if (s.captureDevice < 0 && pathExists(pcm + std::to_string(d) + "c/info")) s.captureDevice = d;
        if (s.playbackDevice < 0 && pathExists(pcm + std::to_string(d) + "p/info")) s.playbackDevice = d;
    }
    s.capture = s.captureDevice >= 0;
    s.playback = s.playbackDevice >= 0;
    return s;
}

struct SoundCard {
    int index = -1;
    std::string id;
    std::string text;
    bool usb = false;
    CardStreams streams;
};

inline std::string lowerCased(std::string s) {
    for (char& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

inline std::vector<SoundCard> soundCards(const std::string& procRoot = procAsoundRoot()) {
    std::vector<SoundCard> out;
    std::ifstream cards(procRoot + "/cards");
    std::string line;
    while (std::getline(cards, line)) {
        std::istringstream iss(line);
        int index = -1;
        iss >> index;
        if (iss.fail() || index < 0) {
            if (!out.empty()) out.back().text += "\n" + line;
            continue;
        }
        SoundCard c;
        c.index = index;
        c.text = line;
        const std::string dir = procRoot + "/card" + std::to_string(index);
        c.id = readFirstLine(dir + "/id");
        c.usb = pathExists(dir + "/usbid");
        c.streams = cardStreamsOf(index, procRoot);
        out.push_back(c);
    }
    return out;
}

inline bool isDisplayOrHeadphoneOutput(const SoundCard& c) {
    const std::string named = lowerCased(c.id + " " + c.text);
    return named.find("hdmi") != std::string::npos || c.id == "Headphones" ||
           named.find("bcm2835 headphones") != std::string::npos || named.find("bcm2835 alsa") != std::string::npos;
}

struct AudioSetup {
    enum class Shape { None, Duplex, Split, PlaybackOnly, CaptureOnly };
    std::string captureDev;
    std::string playbackDev;
    std::string captureCardId;
    std::string playbackCardId;
    Shape shape = Shape::None;

    bool present() const { return shape != Shape::None; }
    bool hasCapture() const { return !captureDev.empty(); }
    bool hasPlayback() const { return !playbackDev.empty(); }
    std::string routeKey() const { return present() ? captureDev + kSplitDeviceSeparator + playbackDev : std::string(); }
};

inline const char* shapeName(AudioSetup::Shape shape) {
    switch (shape) {
    case AudioSetup::Shape::Duplex: return "duplex";
    case AudioSetup::Shape::Split: return "split";
    case AudioSetup::Shape::PlaybackOnly: return "playback";
    case AudioSetup::Shape::CaptureOnly: return "capture";
    default: return "none";
    }
}

inline bool needsHdmiPlugin(const SoundCard& c) {
    const std::string named = lowerCased(c.id + " " + c.text);
    return !c.usb && (named.find("vc4hdmi") != std::string::npos || named.find("vc4-hdmi") != std::string::npos);
}

inline std::string pcmDeviceName(const SoundCard& c, int device) {
    const std::string number = std::to_string(device < 0 ? 0 : device);
    return needsHdmiPlugin(c) ? "hdmi:CARD=" + c.id + ",DEV=" + number : "hw:" + c.id + "," + number;
}

inline const SoundCard* cardWithIndex(const std::vector<SoundCard>& cards, int index) {
    for (const SoundCard& c : cards)
        if (c.index == index) return &c;
    return nullptr;
}

inline AudioSetup setupOfCards(const SoundCard* captureCard, const SoundCard* playbackCard) {
    AudioSetup s;
    if (captureCard) {
        s.captureDev = pcmDeviceName(*captureCard, captureCard->streams.captureDevice);
        s.captureCardId = captureCard->id;
    }
    if (playbackCard) {
        s.playbackDev = pcmDeviceName(*playbackCard, playbackCard->streams.playbackDevice);
        s.playbackCardId = playbackCard->id;
    }
    if (captureCard && playbackCard)
        s.shape = captureCard->index == playbackCard->index ? AudioSetup::Shape::Duplex : AudioSetup::Shape::Split;
    else if (playbackCard)
        s.shape = AudioSetup::Shape::PlaybackOnly;
    else if (captureCard)
        s.shape = AudioSetup::Shape::CaptureOnly;
    return s;
}

inline const SoundCard* soleAutoPartner(const std::vector<SoundCard>& cards, bool wantCapture) {
    const SoundCard* found = nullptr;
    int count = 0;
    for (const SoundCard& c : cards) {
        const bool onlyWanted = wantCapture ? (c.streams.capture && !c.streams.playback)
                                            : (c.streams.playback && !c.streams.capture);
        if (!onlyWanted || c.usb || isDisplayOrHeadphoneOutput(c)) continue;
        found = &c;
        count++;
    }
    return count == 1 ? found : nullptr;
}

inline AudioSetup setupAround(const std::vector<SoundCard>& cards, const SoundCard& chosen) {
    if (chosen.streams.capture && chosen.streams.playback) return setupOfCards(&chosen, &chosen);
    if (chosen.streams.playback) return setupOfCards(soleAutoPartner(cards, true), &chosen);
    if (chosen.streams.capture) return setupOfCards(&chosen, soleAutoPartner(cards, false));
    return AudioSetup{};
}

inline const SoundCard* namedCard(const std::vector<SoundCard>& cards, const std::string& dev, const std::string& procRoot) {
    const SoundCard* c = cardWithIndex(cards, cardIndexOfDevice(dev, procRoot));
    return c && (c->streams.capture || c->streams.playback) ? c : nullptr;
}

inline int pcmDeviceNumberOf(const std::string& dev) {
    const size_t comma = dev.find(',');
    if (comma == std::string::npos) return -1;
    const std::string n = dev.substr(comma + 1);
    return !n.empty() && n.size() < 3 && n.find_first_not_of("0123456789") == std::string::npos ? std::stoi(n) : -1;
}

inline SoundCard openingConfiguredDevice(SoundCard c, const std::string& dev, const std::string& procRoot) {
    const int device = pcmDeviceNumberOf(dev);
    if (device < 0) return c;
    const std::string pcm = procRoot + "/card" + std::to_string(c.index) + "/pcm" + std::to_string(device);
    if (pathExists(pcm + "c/info")) c.streams.captureDevice = device;
    if (pathExists(pcm + "p/info")) c.streams.playbackDevice = device;
    return c;
}

inline std::string configuredByName(const std::string& dev) {
    return namesCardIndex(dev) ? std::string() : dev;
}

inline bool splitSetupNamed(const std::vector<SoundCard>& cards, const std::string& configured,
                            const std::string& procRoot, AudioSetup& out) {
    const size_t bar = configured.find(kSplitDeviceSeparator);
    if (bar == std::string::npos) return false;
    const std::string captureName = configuredByName(configured.substr(0, bar));
    const std::string playbackName = configuredByName(configured.substr(bar + 1));
    const SoundCard* capture = namedCard(cards, captureName, procRoot);
    const SoundCard* playback = namedCard(cards, playbackName, procRoot);
    if (!capture || !playback || !capture->streams.capture || !playback->streams.playback) return false;
    const SoundCard captureOpened = openingConfiguredDevice(*capture, captureName, procRoot);
    const SoundCard playbackOpened = openingConfiguredDevice(*playback, playbackName, procRoot);
    out = setupOfCards(&captureOpened, &playbackOpened);
    return true;
}

inline const SoundCard* autoSingleDirectionCard(const std::vector<SoundCard>& cards) {
    const SoundCard* best = nullptr;
    int bestScore = -1;
    for (const SoundCard& c : cards) {
        if (isDisplayOrHeadphoneOutput(c)) continue;
        if (!c.streams.capture && !c.streams.playback) continue;
        const int score = (c.streams.playback ? 4 : 0) + (c.streams.capture ? 2 : 0) + (c.usb ? 1 : 0);
        if (score > bestScore) { bestScore = score; best = &c; }
    }
    return best;
}

inline AudioSetup chooseAudioSetup(const std::string& configured, const std::string& instrumentMatch,
                                   const std::string& ko2Match, const std::string& excludeDevice,
                                   const std::string& procRoot = procAsoundRoot()) {
    std::vector<SoundCard> cards = soundCards(procRoot);
    AudioSetup split;
    if (configured.find(kSplitDeviceSeparator) != std::string::npos) {
        std::vector<SoundCard> nameable = cards;
        nameable.erase(std::remove_if(nameable.begin(), nameable.end(), [&](const SoundCard& c) { return c.id == cardIdOfDevice(excludeDevice); }), nameable.end());
        if (splitSetupNamed(nameable, configured, procRoot, split)) return split;
    }
    const std::string single = configured.find(kSplitDeviceSeparator) == std::string::npos ? configuredByName(configured) : std::string();
    const std::string excludeId = cardIdOfDevice(excludeDevice);
    cards.erase(std::remove_if(cards.begin(), cards.end(), [&](const SoundCard& c) {
                    return isUnnamedKeyboard(c.text.substr(0, c.text.find('\n')), c.index, { single, instrumentMatch }, procRoot) ||
                           (!excludeId.empty() && c.id == excludeId) || (!c.streams.capture && !c.streams.playback);
                }), cards.end());
    const SoundCard* named = namedCard(cards, single, procRoot);
    if (named && !isFullDuplexCard(named->index, procRoot)) return setupAround(cards, openingConfiguredDevice(*named, single, procRoot));
    if (!audioInterfaceCards(excludeDevice, procRoot, { single, instrumentMatch }).empty()) {
        const std::string dev = selectAudioInterface(single, instrumentMatch, ko2Match, excludeDevice, false, procRoot);
        if (const SoundCard* chosen = namedCard(cards, dev, procRoot))
            return setupAround(cards, openingConfiguredDevice(*chosen, dev, procRoot));
    }
    const int matched = cardIndexNamed(instrumentMatch, procRoot);
    if (const SoundCard* byName = cardWithIndex(cards, matched)) return setupAround(cards, *byName);
    if (const SoundCard* any = autoSingleDirectionCard(cards)) return setupAround(cards, *any);
    return AudioSetup{};
}

inline std::string desiredAudioSetupKey(const std::string& configured, const std::string& instrumentMatch,
                                        const std::string& ko2Match, const std::string& excludeDevice,
                                        const std::string& procRoot = procAsoundRoot()) {
    return chooseAudioSetup(configured, instrumentMatch, ko2Match, excludeDevice, procRoot).routeKey();
}

inline AudioSetup audioSetupOfRouteKey(const std::string& key) {
    AudioSetup s;
    const size_t bar = key.find(kSplitDeviceSeparator);
    if (bar == std::string::npos) return s;
    s.captureDev = key.substr(0, bar);
    s.playbackDev = key.substr(bar + 1);
    s.captureCardId = cardIdOfDevice(s.captureDev);
    s.playbackCardId = cardIdOfDevice(s.playbackDev);
    if (s.hasCapture() && s.hasPlayback())
        s.shape = s.captureCardId == s.playbackCardId ? AudioSetup::Shape::Duplex : AudioSetup::Shape::Split;
    else if (s.hasPlayback())
        s.shape = AudioSetup::Shape::PlaybackOnly;
    else if (s.hasCapture())
        s.shape = AudioSetup::Shape::CaptureOnly;
    return s;
}

inline bool routeKeyPresent(const std::string& key, const std::string& procRoot = procAsoundRoot()) {
    const AudioSetup s = audioSetupOfRouteKey(key);
    return s.present() && (!s.hasCapture() || cardIndexOfDevice(s.captureDev, procRoot) >= 0) &&
           (!s.hasPlayback() || cardIndexOfDevice(s.playbackDev, procRoot) >= 0);
}

}

#endif
