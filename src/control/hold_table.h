#ifndef ALOOP_HOLD_TABLE_H
#define ALOOP_HOLD_TABLE_H

#include <cstdint>

namespace aloop {

constexpr int kDialsOfAHold = 8;

enum class Picture : uint8_t { Dark, Level, Filter, Echo, Reverb, Pitch, Gate, Decay, Width, Drive };

enum class Hold : uint8_t { Live, Drum };

enum class KeysMeanwhile : uint8_t { AsAlways, RecordADrum };

enum class Travel : uint8_t { Straight, WholeSteps, BothWaysFromTheMiddle };

struct Reach {
    const char* parameter = nullptr;
    float back = 0.0f;
    float forward = 1.0f;
};

struct HoldDialRow {
    Picture picture = Picture::Dark;
    const char* name = "";
    Travel travel = Travel::Straight;
    Reach first{};
    Reach second{};
};

struct HoldRow {
    Hold held;
    uint8_t button;
    const char* name;
    uint32_t colour;
    bool returns;
    KeysMeanwhile keys;
    HoldDialRow dials[kDialsOfAHold];
};

constexpr HoldRow kHoldTable[] = {
    { Hold::Live, 64, "LIVE", 0x2BD66B, true, KeysMeanwhile::AsAlways, {
        { Picture::Level,  "LEVEL",  Travel::Straight,              { "input1/level" }, { "input2/level" } },
        { Picture::Filter, "FILTER", Travel::BothWaysFromTheMiddle, { "fx/lp" }, { "fx/hp" } },
        { Picture::Echo,   "ECHO",   Travel::Straight,              { "throw/delay" } },
        { Picture::Reverb, "REVERB", Travel::Straight,              { "throw/reverb" } },
        { Picture::Pitch,  "PITCH",  Travel::WholeSteps,            { "fx/pitch", -12.0f, 12.0f } },
        { Picture::Gate,   "GATE",   Travel::Straight,              { "fx/dubgate/amt" } },
        {},
        { Picture::Drive,  "DRIVE",  Travel::Straight,              { "live/drive" } },
    } },
    { Hold::Drum, 66, "DRUM", 0xFF8A1F, true, KeysMeanwhile::RecordADrum, {
        { Picture::Level,  "LEVEL",  Travel::Straight,              { "drums/level" } },
        { Picture::Filter, "FILTER", Travel::Straight,              { "drums/filter" } },
        { Picture::Echo,   "ECHO",   Travel::Straight,              { "drums/delay" } },
        { Picture::Reverb, "REVERB", Travel::Straight,              { "drums/reverb" } },
        { Picture::Pitch,  "PITCH",  Travel::WholeSteps,            { "drums/pitch", -12.0f, 12.0f } },
        { Picture::Decay,  "DECAY",  Travel::Straight,              { "drums/decay" } },
        {},
        { Picture::Drive,  "DRIVE",  Travel::Straight,              { "drums/drive" } },
    } },
};
constexpr int kHolds = (int)(sizeof(kHoldTable) / sizeof(kHoldTable[0]));

constexpr const HoldRow& holdRow(Hold held) { return kHoldTable[(int)held]; }

namespace hold_table {

constexpr bool same(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

constexpr bool isWhole(const HoldDialRow& d) {
    if (d.picture == Picture::Dark) return !d.first.parameter && !d.name[0];
    return d.name[0] && d.first.parameter && (d.travel != Travel::BothWaysFromTheMiddle || d.second.parameter);
}

constexpr bool everyRowIsWhole() {
    for (int h = 0; h < kHolds; h++) {
        if ((int)kHoldTable[h].held != h || !kHoldTable[h].name[0] || kHoldTable[h].colour == 0) return false;
        for (const HoldDialRow& d : kHoldTable[h].dials) if (!isWhole(d)) return false;
    }
    return true;
}

constexpr bool everyParameterHasOneHold() {
    const char* seen[kHolds * kDialsOfAHold * 2] = {};
    int count = 0;
    for (const HoldRow& row : kHoldTable)
        for (const HoldDialRow& d : row.dials)
            for (const char* name : { d.first.parameter, d.second.parameter }) {
                if (!name) continue;
                for (int i = 0; i < count; i++) if (same(seen[i], name)) return false;
                seen[count++] = name;
            }
    return true;
}

constexpr bool noPictureTwiceInAHold() {
    for (const HoldRow& row : kHoldTable)
        for (int a = 0; a < kDialsOfAHold; a++)
            for (int b = a + 1; b < kDialsOfAHold; b++)
                if (row.dials[a].picture != Picture::Dark && row.dials[a].picture == row.dials[b].picture) return false;
    return true;
}

static_assert(everyRowIsWhole());
static_assert(everyParameterHasOneHold());
static_assert(noPictureTwiceInAHold());

}

}

#endif
