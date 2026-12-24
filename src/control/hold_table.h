#ifndef ALOOP_HOLD_TABLE_H
#define ALOOP_HOLD_TABLE_H

#include <cstdint>

namespace aloop {

constexpr int kDialsOfAHold = 8;
constexpr int kDialThePitchKnobTurns = 6;

enum class Picture : uint8_t {
    Dark, Level, Filter, Echo, Reverb, Pitch, Gate, Decay, Width, Drive, Repeats, Start, Length, Speed, Stop, Rate, Tone, Comb, Crush, Wobble, Cloud, Noise,
    Scatter, Shimmer, Pump, Peak, Time, Pan, Offbeat, Gallop, Tremolo, Shorten, Swell, Drops,
    Form, Choice, Swing, Accent, Attack, Sustain, Release, Glide, Latch, Tempo, Light, Quantise, Strum, Depth, Sub, Bars, Cross, Fetch, Keys, Family, Kit, Type
};

constexpr uint8_t kEveryLoopPad = 255;

enum class Hold : uint8_t { Live, Drum, Automation, Loop, Half, Double, Repeat, Metronome };

enum class Keeps : uint8_t { ReturnOnRelease, RepeatInTheLoop, FollowTheHand };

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
    Keeps keeps;
    KeysMeanwhile keys;
    HoldDialRow dials[kDialsOfAHold];
};

inline constexpr HoldRow kHoldTable[] = {
    { Hold::Live, 64, "LIVE", 0x2BD66B, true, Keeps::ReturnOnRelease, KeysMeanwhile::AsAlways, {
        { Picture::Level,  "LEVEL",  Travel::Straight,              { "input1/level" }, { "input2/level" } },
        { Picture::Filter, "FILTER", Travel::BothWaysFromTheMiddle, { "fx/lp" }, { "fx/hp" } },
        { Picture::Echo,   "ECHO",   Travel::Straight,              { "throw/delay" } },
        { Picture::Reverb, "REVERB", Travel::Straight,              { "throw/reverb" } },
        { Picture::Pitch,  "PITCH",  Travel::WholeSteps,            { "fx/pitch", -12.0f, 12.0f } },
        { Picture::Gate,   "GATE",   Travel::Straight,              { "fx/dubgate/amt" } },
        {},
        { Picture::Drive,  "DRIVE",  Travel::Straight,              { "live/drive" } },
    } },
    { Hold::Drum, 66, "DRUM", 0xFF8A1F, true, Keeps::ReturnOnRelease, KeysMeanwhile::RecordADrum, {
        { Picture::Level,  "LEVEL",  Travel::Straight,              { "drums/level" } },
        { Picture::Filter, "FILTER", Travel::Straight,              { "drums/filter" } },
        { Picture::Echo,   "ECHO",   Travel::Straight,              { "drums/delay" } },
        { Picture::Reverb, "REVERB", Travel::Straight,              { "drums/reverb" } },
        { Picture::Pitch,  "PITCH",  Travel::WholeSteps,            { "drums/pitch", -12.0f, 12.0f } },
        { Picture::Decay,  "DECAY",  Travel::Straight,              { "drums/decay" } },
        {},
        { Picture::Drive,  "DRIVE",  Travel::Straight,              { "drums/drive" } },
    } },
    { Hold::Automation, 7, "AUTOMATION", 0xB66BFF, false, Keeps::RepeatInTheLoop, KeysMeanwhile::AsAlways, {
        { Picture::Pump, "PUMP" }, { Picture::Gate, "GATE" }, { Picture::Offbeat, "OFFBEAT" }, { Picture::Gallop, "GALLOP" },
        { Picture::Tremolo, "TREMOLO" }, { Picture::Shorten, "SHORTEN" }, { Picture::Swell, "SWELL" }, { Picture::Drops, "DROPS" },
    } },
    { Hold::Loop, kEveryLoopPad, "LOOP", 0xF4C430, false, Keeps::RepeatInTheLoop, KeysMeanwhile::AsAlways, {
        { Picture::Level, "LEVEL" }, { Picture::Filter, "FILTER" }, { Picture::Echo, "DELAY" }, { Picture::Reverb, "REVERB" },
        { Picture::Pitch, "PITCH" }, { Picture::Decay, "DECAY" }, { Picture::Drive, "DRIVE" }, { Picture::Start, "START" },
    } },
    { Hold::Half, 70, "HALF", 0x3FA9F5, true, Keeps::ReturnOnRelease, KeysMeanwhile::AsAlways, {
        { Picture::Glide,  "GLIDE",  Travel::Straight,              { "speed/glide" } },
        { Picture::Filter, "FILTER", Travel::BothWaysFromTheMiddle, { "fx/lp" }, { "fx/hp" } },
        { Picture::Echo,   "ECHO",   Travel::Straight,              { "throw/delay" } },
        { Picture::Reverb, "REVERB", Travel::Straight,              { "throw/reverb" } },
        { Picture::Pitch,  "PITCH",  Travel::WholeSteps,            { "fx/pitch", -12.0f, 12.0f } },
        { Picture::Gate,   "GATE",   Travel::Straight,              { "fx/dubgate/amt" } },
        { Picture::Wobble, "WOW",    Travel::Straight,              { "fx/warble" } },
        { Picture::Stop,   "STOP",   Travel::Straight,              { "speed/stop" } },
    } },
    { Hold::Double, 71, "DOUBLE", 0xF55FA0, true, Keeps::ReturnOnRelease, KeysMeanwhile::AsAlways, {
        { Picture::Glide,  "GLIDE",  Travel::Straight,              { "speed/glide" } },
        { Picture::Filter, "FILTER", Travel::BothWaysFromTheMiddle, { "fx/lp" }, { "fx/hp" } },
        { Picture::Echo,   "ECHO",   Travel::Straight,              { "throw/delay" } },
        { Picture::Reverb, "REVERB", Travel::Straight,              { "throw/reverb" } },
        { Picture::Pitch,  "PITCH",  Travel::WholeSteps,            { "fx/pitch", -12.0f, 12.0f } },
        { Picture::Gate,   "GATE",   Travel::Straight,              { "fx/dubgate/amt" } },
        { Picture::Wobble, "WOW",    Travel::Straight,              { "fx/warble" } },
        { Picture::Stop,   "STOP",   Travel::Straight,              { "speed/stop" } },
    } },
    { Hold::Repeat, 82, "REPEAT", 0x7CE0C3, true, Keeps::ReturnOnRelease, KeysMeanwhile::AsAlways, {
        { Picture::Swell,  "CLIMB",  Travel::Straight,              { "repeat/climb" } },
        { Picture::Filter, "FILTER", Travel::BothWaysFromTheMiddle, { "fx/lp" }, { "fx/hp" } },
        { Picture::Echo,   "ECHO",   Travel::Straight,              { "throw/delay" } },
        { Picture::Reverb, "REVERB", Travel::Straight,              { "throw/reverb" } },
        { Picture::Pitch,  "PITCH",  Travel::WholeSteps,            { "fx/pitch", -12.0f, 12.0f } },
        { Picture::Decay,  "DECAY",  Travel::Straight,              { "repeat/decay" } },
        { Picture::Choice, "CHANCE", Travel::Straight,              { "repeat/chance" } },
        { Picture::Gate,   "GATE",   Travel::Straight,              { "fx/dubgate/amt" } },
    } },
    { Hold::Metronome, 15, "METRONOME", 0xE8D5A3, false, Keeps::FollowTheHand, KeysMeanwhile::AsAlways, {
        { Picture::Tempo, "TEMPO" }, {}, {}, {}, {}, {}, {}, {},
    } },
};
constexpr int kHolds = (int)(sizeof(kHoldTable) / sizeof(kHoldTable[0]));

constexpr const HoldRow& holdRow(Hold held) { return kHoldTable[(int)held]; }

namespace hold_table {

constexpr bool same(const char* a, const char* b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}

constexpr bool isWhole(const HoldRow& row, const HoldDialRow& d) {
    if (d.picture == Picture::Dark) return !d.first.parameter && !d.name[0];
    if (!row.returns) return d.name[0] && !d.first.parameter;
    return d.name[0] && d.first.parameter && (d.travel != Travel::BothWaysFromTheMiddle || d.second.parameter);
}

constexpr bool everyRowIsWhole() {
    for (int h = 0; h < kHolds; h++) {
        if ((int)kHoldTable[h].held != h || !kHoldTable[h].name[0] || kHoldTable[h].colour == 0) return false;
        if (kHoldTable[h].returns != (kHoldTable[h].keeps == Keeps::ReturnOnRelease)) return false;
        for (const HoldDialRow& d : kHoldTable[h].dials) if (!isWhole(kHoldTable[h], d)) return false;
    }
    return true;
}

constexpr bool noParameterTwiceInAHold() {
    for (const HoldRow& row : kHoldTable) {
        const char* seen[kDialsOfAHold * 2] = {};
        int count = 0;
        for (const HoldDialRow& d : row.dials)
            for (const char* name : { d.first.parameter, d.second.parameter }) {
                if (!name) continue;
                for (int i = 0; i < count; i++) if (same(seen[i], name)) return false;
                seen[count++] = name;
            }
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
static_assert(noParameterTwiceInAHold());
static_assert(noPictureTwiceInAHold());
static_assert((int)Picture::Type == 55, "the numbers are those of the SMK-420's instrument/screen/signs.h");

}

}

#endif
