#ifndef ALOOP_TELEMETRY_H
#define ALOOP_TELEMETRY_H

#include <cstddef>
#include <cstdint>
#include <string>

namespace aloop {

class AudioThread;

struct BeatPadMark {
    int      index       = -1;
    int      flash       = 0;
    int      background  = 0;
    int64_t  lateMicros  = 0;
    int64_t  ageMs       = -1;
    uint64_t seq         = 0;
    double   bpm         = 0.0;
};

void publishBeatPadMark(int index, int64_t lateMicros, double bpm, int flash, int background);
BeatPadMark beatPadMark();

class Telemetry {
public:
    void start(int udpPort = 4445, const AudioThread* audioOrNull = nullptr, const std::string& runDir = "/run/aloop");
    void stop();

    int queryFd() const;
    void answerQueries();
    void refreshStatusFile();

private:
    size_t buildStatus(char* json, size_t jsonCapacity) const;

    const AudioThread* audio_ = nullptr;
    int64_t lastStatusFileMs_ = -1;
};

}
#endif
