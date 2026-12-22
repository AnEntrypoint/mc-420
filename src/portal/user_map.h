#ifndef ALOOP_USER_MAP_H
#define ALOOP_USER_MAP_H

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace aloop {

constexpr const char* kUserMapPath = "/etc/aloop-midimap.conf";

enum class UserMapMode : uint8_t { Direct, Relative2s, RelativeSigned, RelativeOffset, Ignore };

struct UserMapRow {
    std::string controller;
    uint8_t inType = 0, inChannel = 0, inNumber = 0;
    uint8_t outType = 0, outChannel = 0, outNumber = 0;
    UserMapMode mode = UserMapMode::Direct;
};

inline bool userMapType(const char* word, uint8_t& type) {
    if (!strcmp(word, "note")) { type = 0x90; return true; }
    if (!strcmp(word, "cc")) { type = 0xB0; return true; }
    return false;
}

inline bool userMapMode(const char* word, UserMapMode& mode) {
    static constexpr const char* kNames[] = { "direct", "rel2s", "relsigned", "reloffset", "ignore" };
    for (int i = 0; i < 5; i++) if (!strcmp(word, kNames[i])) { mode = (UserMapMode)i; return true; }
    return false;
}

inline bool parseUserMapLine(const char* line, UserMapRow& row) {
    char controller[64] = {}, inType[8] = {}, outType[8] = {}, mode[12] = {};
    int inCh = 0, inNum = 0, outCh = 0, outNum = 0;
    if (sscanf(line, "%63[^|]|%7s %d %d %7s %d %d %11s", controller, inType, &inCh, &inNum, outType, &outCh, &outNum, mode) != 8) return false;
    if (!userMapType(inType, row.inType) || !userMapType(outType, row.outType) || !userMapMode(mode, row.mode)) return false;
    auto in = [](int v, int top) { return v >= 0 && v <= top; };
    if (!in(inCh, 15) || !in(outCh, 15) || !in(inNum, 127) || !in(outNum, 127)) return false;
    row.controller = controller;
    row.inChannel = (uint8_t)inCh; row.inNumber = (uint8_t)inNum;
    row.outChannel = (uint8_t)outCh; row.outNumber = (uint8_t)outNum;
    return true;
}

class UserMap {
public:
    static UserMap load(const char* path = kUserMapPath) {
        UserMap map;
        FILE* f = fopen(path, "r");
        if (!f) return map;
        char line[256];
        UserMapRow row;
        while (fgets(line, sizeof line, f)) if (parseUserMapLine(line, row)) map.rows_.push_back(row);
        fclose(f);
        return map;
    }

    bool empty() const { return rows_.empty(); }
    size_t size() const { return rows_.size(); }

    const UserMapRow* find(const char* controller, uint8_t type, uint8_t channel, uint8_t number) const {
        for (const UserMapRow& r : rows_)
            if (r.inType == type && r.inChannel == channel && r.inNumber == number && r.controller == controller) return &r;
        return nullptr;
    }

private:
    std::vector<UserMapRow> rows_;
};

}

#endif
