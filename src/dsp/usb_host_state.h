#ifndef ALOOP_USB_HOST_STATE_H
#define ALOOP_USB_HOST_STATE_H

#include <dirent.h>

#include <cstdio>
#include <cstring>
#include <string>

namespace aloop {

constexpr const char* kUdcClassRoot = "/sys/class/udc";
constexpr const char* kUdcListeningState = "configured";

enum class UsbHostState { NoGadgetPort, Listening, Away };

inline bool udcStateIs(const std::string& stateFile, const char* wanted) {
    FILE* f = std::fopen(stateFile.c_str(), "r");
    if (!f) return false;
    char state[32] = {};
    const bool read = std::fgets(state, sizeof state, f) != nullptr;
    std::fclose(f);
    if (!read) return false;
    state[std::strcspn(state, "\r\n")] = '\0';
    return std::strcmp(state, wanted) == 0;
}

inline UsbHostState usbHostState(const std::string& udcRoot = kUdcClassRoot) {
    DIR* dir = opendir(udcRoot.c_str());
    if (!dir) return UsbHostState::NoGadgetPort;
    bool anyPort = false;
    bool listening = false;
    while (const dirent* entry = readdir(dir)) {
        if (entry->d_name[0] == '.') continue;
        anyPort = true;
        listening = listening || udcStateIs(udcRoot + "/" + entry->d_name + "/state", kUdcListeningState);
    }
    closedir(dir);
    if (!anyPort) return UsbHostState::NoGadgetPort;
    return listening ? UsbHostState::Listening : UsbHostState::Away;
}

inline bool usbMirrorWanted(UsbHostState state) { return state != UsbHostState::Away; }

}

#endif
