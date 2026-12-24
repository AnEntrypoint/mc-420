#ifndef ALOOP_NOTE_PATTERN_H
#define ALOOP_NOTE_PATTERN_H

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <type_traits>

namespace aloop {

constexpr int kPatternBeats = 16;
constexpr int kTicksPerBeat = 960;
constexpr int kPatternTicks = kPatternBeats * kTicksPerBeat;
constexpr int kMaxPatternNotes = 512;
constexpr int kMaxPatternPoints = 1024;
constexpr int kPlayDials = 8;
constexpr int kPlayPages = 2;

enum class PlayMode : uint8_t { Free = 0, Repeat = 1, Sequence = 2 };
enum PlayPage : int { kArpPage = 0, kSequencePage = 1 };

enum ArpDial : int { kArpRate = 0, kArpGate, kArpSwing, kArpOctaves, kArpDirection, kArpLatch, kArpAccent, kArpTranspose };
enum SequenceDial : int { kSeqLength = 0, kSeqGate, kSeqSwing, kSeqQuantize, kSeqGrid, kSeqCapture, kSeqAccent, kSeqTranspose };

enum class ArpDirection : uint8_t { Up = 0, Down, UpDown, Random, AsPlayed };

enum class SoundBank : uint8_t { Dub = 0, DubShift, Build, Sampler, Cloud, Synth, SynthShift, BuildHold = 8, CloudHold = 9 };
constexpr int kPatternPage = 7;
constexpr int kSoundBanks = 10;
constexpr int kFirstSoundLane = kPlayPages * kPlayDials;
constexpr int kAutomationLanes = kFirstSoundLane + kSoundBanks * kPlayDials;

constexpr int playLane(int page, int dial) { return page * kPlayDials + dial; }
constexpr int soundLane(SoundBank bank, int dial) { return kFirstSoundLane + (int)bank * kPlayDials + dial; }
constexpr bool isSoundLane(int lane) { return lane >= kFirstSoundLane && lane < kAutomationLanes; }
constexpr SoundBank soundLaneBank(int lane) { return (SoundBank)((lane - kFirstSoundLane) / kPlayDials); }
constexpr int soundLaneDial(int lane) { return (lane - kFirstSoundLane) % kPlayDials; }
constexpr bool isSettingLane(int lane) {
    return lane == playLane(kArpPage, kArpLatch) || lane == playLane(kSequencePage, kSeqLength) || lane == playLane(kSequencePage, kSeqCapture);
}

struct PatternNote {
    uint16_t tick;
    uint16_t lengthTicks;
    uint8_t note;
    uint8_t velocity;
};

struct PatternPoint {
    uint16_t tick;
    uint16_t value;
    uint8_t lane;
    uint8_t reserved;
};

struct NotePattern {
    uint16_t dial[kPlayPages][kPlayDials];
    uint16_t noteCount;
    uint16_t pointCount;
    PatternNote notes[kMaxPatternNotes];
    PatternPoint points[kMaxPatternPoints];

    bool empty() const { return noteCount == 0 && pointCount == 0; }
};
static_assert(std::is_trivially_copyable<NotePattern>::value, "a pattern is stored and handed over by plain copy");

constexpr uint16_t packUnit(float v) { return v <= 0.0f ? 0 : v >= 1.0f ? 65535 : (uint16_t)(v * 65535.0f + 0.5f); }
constexpr float unpackUnit(uint16_t v) { return (float)v / 65535.0f; }

constexpr float kArpRateBeats[] = { 4.0f, 2.0f, 1.0f, 2.0f / 3.0f, 0.5f, 1.0f / 3.0f, 0.25f, 1.0f / 6.0f, 0.125f, 1.0f / 12.0f, 0.0625f };
constexpr int kArpRates = (int)(sizeof kArpRateBeats / sizeof kArpRateBeats[0]);
constexpr int kArpRateTicks[kArpRates] = { 3840, 1920, 960, 640, 480, 320, 240, 160, 120, 80, 60 };
constexpr int kSequenceLengths[] = { 1, 2, 3, 4, 6, 8, 12, 16 };
constexpr int kSequenceLengthCount = 8;
constexpr int kSequenceGridTicks[] = { 960, 480, 320, 240, 160, 120 };
constexpr int kSequenceGridCount = 6;
constexpr int kArpDirections = 5;
constexpr int kArpMaxOctaves = 4;
constexpr int kMaxTranspose = 24;

constexpr int dialChoice(float v01, int count) {
    const int i = (int)(v01 * (float)count);
    return i < 0 ? 0 : i >= count ? count - 1 : i;
}
constexpr float choiceCentre(int index, int count) { return ((float)index + 0.5f) / (float)count; }

constexpr float kPlayDialDefaults[kPlayPages][kPlayDials] = {
    { choiceCentre(6, kArpRates), 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.5f },
    { 1.0f, 0.5f, 0.0f, 0.0f, choiceCentre(3, kSequenceGridCount), 1.0f, 0.0f, 0.5f },
};

inline void resetPattern(NotePattern& p) {
    p.noteCount = 0;
    p.pointCount = 0;
    for (int page = 0; page < kPlayPages; page++)
        for (int d = 0; d < kPlayDials; d++) p.dial[page][d] = packUnit(kPlayDialDefaults[page][d]);
}

struct ArpSettings {
    int stepTicks;
    float gate;
    float swing;
    int octaves;
    ArpDirection direction;
    bool latch;
    float accent;
    int transpose;
};

struct SequenceSettings {
    int lengthTicks;
    float gateScale;
    float swing;
    float quantize;
    int gridTicks;
    bool capture;
    float accent;
    int transpose;
};

inline int transposeFromDial(float v) { return (int)std::lround((v - 0.5f) * 2.0f * (float)kMaxTranspose); }

inline ArpSettings arpSettings(const float (&d)[kPlayDials]) {
    return ArpSettings{ kArpRateTicks[dialChoice(d[kArpRate], kArpRates)],
                        0.05f + 0.95f * d[kArpGate],
                        d[kArpSwing],
                        1 + dialChoice(d[kArpOctaves], kArpMaxOctaves),
                        (ArpDirection)dialChoice(d[kArpDirection], kArpDirections),
                        d[kArpLatch] >= 0.5f,
                        d[kArpAccent],
                        transposeFromDial(d[kArpTranspose]) };
}

inline SequenceSettings sequenceSettings(const float (&d)[kPlayDials]) {
    const float gate = d[kSeqGate];
    const bool asPlayed = gate > 0.47f && gate < 0.53f;
    return SequenceSettings{ kSequenceLengths[dialChoice(d[kSeqLength], kSequenceLengthCount)] * kTicksPerBeat,
                             asPlayed ? 1.0f : std::exp2((gate - 0.5f) * 4.0f),
                             d[kSeqSwing],
                             d[kSeqQuantize],
                             kSequenceGridTicks[dialChoice(d[kSeqGrid], kSequenceGridCount)],
                             d[kSeqCapture] >= 0.5f,
                             d[kSeqAccent],
                             transposeFromDial(d[kSeqTranspose]) };
}

constexpr uint32_t kPatternMagic = 0x504e4c41u;
constexpr uint16_t kPatternVersion = 1;
constexpr size_t kPatternHeaderBytes = 4 + 2 + 2 + 2 + kPlayPages * kPlayDials * 2;
constexpr size_t kPatternNoteBytes = 6;
constexpr size_t kPatternPointBytes = 5;
constexpr size_t kMaxPatternBytes = kPatternHeaderBytes + kMaxPatternNotes * kPatternNoteBytes + kMaxPatternPoints * kPatternPointBytes;

constexpr size_t patternBytes(const NotePattern& p) {
    return kPatternHeaderBytes + p.noteCount * kPatternNoteBytes + p.pointCount * kPatternPointBytes;
}

constexpr int kFirstStationFileLane = kFirstSoundLane + 10 * kPlayDials;
constexpr uint8_t kLaneOfARetiredDial = 255;
constexpr int kDubPitchDial = 6;
constexpr uint8_t kDubPitchLane = (uint8_t)soundLane(SoundBank::Dub, kDubPitchDial);
constexpr uint8_t kDubPitchFileLane = (uint8_t)soundLane((SoundBank)kPatternPage, kDubPitchDial);
constexpr uint8_t fileLaneOf(uint8_t lane) {
    if (!isSoundLane(lane)) return lane;
    if (lane == kDubPitchLane) return kDubPitchFileLane;
    const int bank = (int)soundLaneBank(lane), dial = soundLaneDial(lane);
    if (bank == (int)SoundBank::Build) return (uint8_t)(kFirstStationFileLane + dial);
    if (bank == (int)SoundBank::Cloud) return (uint8_t)(kFirstStationFileLane + kPlayDials + dial);
    return lane;
}
constexpr uint8_t laneOfFile(uint8_t fileLane) {
    if (fileLane == kDubPitchFileLane) return kDubPitchLane;
    if (fileLane >= kFirstStationFileLane && fileLane < kFirstStationFileLane + kPlayDials)
        return (uint8_t)soundLane(SoundBank::Build, fileLane - kFirstStationFileLane);
    if (fileLane >= kFirstStationFileLane + kPlayDials && fileLane < kFirstStationFileLane + 2 * kPlayDials)
        return (uint8_t)soundLane(SoundBank::Cloud, fileLane - kFirstStationFileLane - kPlayDials);
    return fileLaneOf(fileLane) == fileLane ? fileLane : kLaneOfARetiredDial;
}

inline size_t writePattern(const NotePattern& p, uint8_t* out, size_t cap) {
    if (cap < patternBytes(p)) return 0;
    uint8_t* at = out;
    auto put8 = [&](uint8_t v) { *at++ = v; };
    auto put16 = [&](uint16_t v) { put8((uint8_t)v); put8((uint8_t)(v >> 8)); };
    put16((uint16_t)kPatternMagic);
    put16((uint16_t)(kPatternMagic >> 16));
    put16(kPatternVersion);
    put16(p.noteCount);
    put16(p.pointCount);
    for (const auto& page : p.dial) for (uint16_t v : page) put16(v);
    for (int i = 0; i < p.noteCount; i++) {
        put16(p.notes[i].tick);
        put16(p.notes[i].lengthTicks);
        put8(p.notes[i].note);
        put8(p.notes[i].velocity);
    }
    for (int i = 0; i < p.pointCount; i++) {
        put16(p.points[i].tick);
        put16(p.points[i].value);
        put8(fileLaneOf(p.points[i].lane));
    }
    return (size_t)(at - out);
}

inline bool readPattern(const uint8_t* in, size_t n, NotePattern& out) {
    if (n < kPatternHeaderBytes) return false;
    const uint8_t* at = in;
    auto get8 = [&]() { return *at++; };
    auto get16 = [&]() { const uint16_t lo = get8(); return (uint16_t)(lo | (uint16_t)(get8() << 8)); };
    const uint32_t magicLow = get16();
    if ((magicLow | ((uint32_t)get16() << 16)) != kPatternMagic || get16() != kPatternVersion) return false;
    NotePattern p;
    std::memset(&p, 0, sizeof p);
    p.noteCount = get16();
    p.pointCount = get16();
    if (p.noteCount > kMaxPatternNotes || p.pointCount > kMaxPatternPoints || n < patternBytes(p)) return false;
    for (auto& page : p.dial) for (uint16_t& v : page) v = get16();
    int lastTick = 0;
    for (int i = 0; i < p.noteCount; i++) {
        PatternNote& note = p.notes[i];
        note.tick = get16();
        note.lengthTicks = get16();
        note.note = get8();
        note.velocity = get8();
        if (note.tick < lastTick || note.tick >= kPatternTicks || note.lengthTicks > kPatternTicks || note.note > 127 || note.velocity < 1 || note.velocity > 127) return false;
        lastTick = note.tick;
    }
    lastTick = 0;
    int kept = 0;
    for (int i = 0; i < p.pointCount; i++) {
        PatternPoint point{};
        point.tick = get16();
        point.value = get16();
        point.lane = laneOfFile(get8());
        if (point.tick < lastTick || point.tick >= kPatternTicks) return false;
        lastTick = point.tick;
        if (point.lane == kLaneOfARetiredDial) continue;
        if (point.lane >= kAutomationLanes) return false;
        p.points[kept++] = point;
    }
    p.pointCount = (uint16_t)kept;
    for (int i = kept; i < kMaxPatternPoints; i++) p.points[i] = PatternPoint{};
    out = p;
    return true;
}

}
#endif
