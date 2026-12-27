#ifndef ALOOP_TEST_SESSION_H
#define ALOOP_TEST_SESSION_H

#include "controller_profile.h"

#include <algorithm>
#include <cstdint>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

struct Touch {
    int64_t atMicros = 0;
    aloop::MidiMsg message{};
};
using Session = std::vector<Touch>;

constexpr uint8_t kUnplugs = 0xF0;
constexpr uint8_t kAllLetGo = 0xF1;
constexpr int kHands = 2;

inline int handOf(const aloop::MidiMsg& m) { return m.channel >> 4 & (kHands - 1); }
inline bool lettingGo(const aloop::MidiMsg& m) { return m.type == kUnplugs || m.type == kAllLetGo; }
inline aloop::MidiMsg heardAs(aloop::MidiMsg m) {
    m.channel &= 15;
    return m;
}
inline int fingerOf(const aloop::MidiMsg& m) { return m.channel << 7 | m.d1; }

inline bool lands(const aloop::MidiMsg& m) { return m.type == aloop::kNoteOn && m.d2 > 0; }
inline bool lifts(const aloop::MidiMsg& m) { return m.type == aloop::kNoteOff || (m.type == aloop::kNoteOn && m.d2 == 0); }

inline void inOrder(Session& s) {
    std::stable_sort(s.begin(), s.end(), [](const Touch& a, const Touch& b) { return a.atMicros < b.atMicros; });
}

inline std::string written(const Session& s) {
    std::ostringstream out;
    for (const Touch& t : s) out << t.atMicros << ' ' << (int)t.message.type << ' ' << (int)t.message.channel << ' ' << (int)t.message.d1 << ' ' << (int)t.message.d2 << '\n';
    return out.str();
}

inline bool readSession(const std::string& path, Session& out) {
    std::ifstream in(path);
    if (!in) return false;
    for (std::string line; std::getline(in, line);) {
        if (line.empty()) continue;
        std::istringstream words(line);
        int64_t at;
        int type, channel, d1, d2;
        if (!(words >> at >> type >> channel >> d1 >> d2)) return false;
        out.push_back({ at, { (uint8_t)type, (uint8_t)channel, (uint8_t)d1, (uint8_t)d2 } });
    }
    return true;
}

#endif
