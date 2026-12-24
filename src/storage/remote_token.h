#ifndef ALOOP_REMOTE_TOKEN_H
#define ALOOP_REMOTE_TOKEN_H

#include "performance_files.h"
#include "sha256.h"

#include <string>

namespace aloop {

constexpr const char* kDeviceRemoteTokenPath = "/run/aloop/remote-token";
constexpr size_t kDeviceRemoteTokenChars = 32;

inline bool isPublishedRemoteToken(const std::string& token) {
    Sha256 h;
    h.add(token.data(), token.size());
    return h.hex() == "7987331a9b4947d2d545119b5192746b559a312b094287a4d1b04fbfe1ad23d6";
}

inline bool isDeviceRemoteToken(const std::string& token) {
    return token.size() == kDeviceRemoteTokenChars && token.find_first_not_of("0123456789abcdef") == std::string::npos && !isPublishedRemoteToken(token);
}

struct RemoteTokenChoice {
    enum class Kind { Device, Owner, Off };
    Kind kind = Kind::Device;
    std::string owner;

    static RemoteTokenChoice ofConfigValue(const std::string& value) {
        if (value.empty()) return { Kind::Off, {} };
        if (isPublishedRemoteToken(value)) return {};
        return { Kind::Owner, value };
    }

    static bool parseLine(const std::string& line, RemoteTokenChoice& choice) {
        const char* const blank = " \t\r\n";
        const size_t key = line.find_first_not_of(blank);
        if (key == std::string::npos || line.compare(key, 5, "token") != 0) return false;
        const size_t equals = line.find_first_not_of(blank, key + 5);
        if (equals == std::string::npos || line[equals] != '=') return false;
        const size_t from = line.find_first_not_of(blank, equals + 1);
        choice = ofConfigValue(from == std::string::npos ? std::string() : line.substr(from, line.find_first_of(blank, from) - from));
        return true;
    }
};

inline std::string readDeviceRemoteToken(const std::string& path) {
    std::string text;
    if (!readTextFile(path, text, 256)) return {};
    text.erase(text.find_last_not_of(" \t\r\n") + 1);
    return isDeviceRemoteToken(text) ? text : std::string();
}

class RemoteToken {
public:
    void choose(const RemoteTokenChoice& choice, const std::string& devicePath = kDeviceRemoteTokenPath) {
        m_choice = choice;
        m_devicePath = devicePath;
    }
    bool off() const { return m_choice.kind == RemoteTokenChoice::Kind::Off; }
    std::string current() const {
        if (off()) return {};
        return m_choice.kind == RemoteTokenChoice::Kind::Owner ? m_choice.owner : readDeviceRemoteToken(m_devicePath);
    }

private:
    RemoteTokenChoice m_choice;
    std::string m_devicePath = kDeviceRemoteTokenPath;
};

inline RemoteToken& remoteToken() {
    static RemoteToken token;
    return token;
}

inline bool sameSecret(const std::string& given, const std::string& expected) {
    if (expected.empty() || given.size() != expected.size()) return false;
    unsigned char diff = 0;
    for (size_t i = 0; i < given.size(); i++) diff |= (unsigned char)(given[i] ^ expected[i]);
    return diff == 0;
}

}

#endif
