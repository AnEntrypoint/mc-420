#ifndef ALOOP_COUNTERS_H
#define ALOOP_COUNTERS_H

#include <cstdint>
#include <string>

namespace aloop {

struct CounterFacts {
    uint64_t missedBlocks = 0;
    uint64_t lostFrames = 0;
    uint64_t blocksRanOver = 0;
    uint32_t longestBlockMicros = 0;
    uint32_t longestBlockOfTheMinuteMicros = 0;
    uint32_t latestStartOfTheMinuteMicros = 0;
    uint32_t blockMicros = 0;
    uint64_t loopsWithoutRoom = 0;
    uint64_t takesStartedLate = 0;
    uint64_t droppedNotes = 0;
    uint64_t synthLate = 0;
    uint64_t clockPulsesHeldUp = 0;
    uint64_t lostRecordingBlocks = 0;
    uint64_t tooLoudSamples = 0;
    uint32_t slowestPressMicros = 0;
};

inline std::string countersSay(const CounterFacts& f) {
    constexpr int64_t kNoLimit = -1;
    constexpr int64_t kSlowPressMicros = 5000;
    std::string out = "{\"counters\":[";
    bool first = true;
    const auto say = [&](const char* name, uint64_t value, const char* unit, int64_t limit, const char* since = "start") {
        out += std::string(first ? "" : ",") + "{\"name\":\"" + name + "\",\"value\":" + std::to_string(value) + ",\"unit\":\"" + unit + "\",\"limit\":" + (limit == kNoLimit ? "null" : std::to_string(limit)) + ",\"since\":\"" + since + "\"}";
        first = false;
    };
    say("missed blocks", f.missedBlocks, "", 0);
    say("lost samples", f.lostFrames, "", 0);
    say("blocks that took too long", f.blocksRanOver, "", 0);
    say("longest block", f.longestBlockMicros, "us", f.blockMicros);
    say("longest block", f.longestBlockOfTheMinuteMicros, "us", f.blockMicros, "minute");
    say("latest start of a block", f.latestStartOfTheMinuteMicros, "us", f.blockMicros, "minute");
    say("loops without room", f.loopsWithoutRoom, "", 0);
    say("takes that began after the press", f.takesStartedLate, "", 0);
    say("dropped notes", f.droppedNotes, "", 0);
    say("late synth blocks", f.synthLate, "", 0);
    say("clock pulses held up", f.clockPulsesHeldUp, "", 0);
    say("lost blocks of a recording", f.lostRecordingBlocks, "", 0);
    say("samples over full level", f.tooLoudSamples, "", kNoLimit);
    say("slowest answer to a press", f.slowestPressMicros, "us", kSlowPressMicros);
    return out + "]}";
}

}

#endif
