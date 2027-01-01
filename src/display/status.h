#ifndef ALOOP_DISPLAY_STATUS_H
#define ALOOP_DISPLAY_STATUS_H

#include "../dsp/audio_thread.h"

#include <cstdint>

namespace aloop {

enum class Transport : uint8_t { Empty, Stopped, Playing, Recording };
enum class LooperState : uint8_t { Empty, Stopped, Playing, Recording };
enum class AlertLevel : uint8_t { None, Warn, Critical };

struct LooperCell {
    LooperState state = LooperState::Empty;
    float level = 0.0f;
    float progress = 0.0f;
};

struct DisplayStatus {
    static constexpr int kLoopers = AudioThread::Telemetry::kLoopers;
    Transport transport = Transport::Empty;
    int recLooper = -1;
    float recSeconds = 0.0f;
    int loopsWithContent = 0;
    double bpm = 0.0;
    int beat = 0;
    int phraseBeats = 0;
    float phrase01 = 0.0f;
    LooperCell loopers[kLoopers];
    int fxBank = 0;
    bool granulator = false;
    bool synth = false;
    int keyHarmony = 0;
    int barsToTheDrop = 0;
    bool shift = false;
    bool muted = false;
    bool usbRec = false;
    bool quantAll = false;
    bool inputRec[2] = {true, true};
    int linkPeers = 0;
    float inLevel = 0.0f;
    float outLevel = 0.0f;
    float cpuPct = 0.0f;
    uint64_t xruns = 0;
    float poolFreePct = 100.0f;
    AlertLevel alertLevel = AlertLevel::None;
    char alert[24] = {};
    bool blink = false;
    bool pulse = false;
};

bool operator==(const LooperCell& a, const LooperCell& b);
bool operator==(const DisplayStatus& a, const DisplayStatus& b);
inline bool operator!=(const DisplayStatus& a, const DisplayStatus& b) { return !(a == b); }

const char* fxBankName(int bank);
const char* transportWord(const DisplayStatus& s, char* buf, int len);

class StatusTracker {
public:
    DisplayStatus update(const AudioThread::Telemetry& t, int sampleRate, int64_t nowMs);

private:
    bool m_seen = false;
    uint64_t m_lastSamples = 0;
    int64_t m_samplesChangedMs = 0;
    uint64_t m_lastXruns = 0;
    int64_t m_xrunMs = -1000000;
    uint64_t m_lastExhausted = 0;
    int64_t m_exhaustedMs = -1000000;
    int m_lastPeers = 0;
    int64_t m_peerLostMs = -1000000;
    int m_recLooper = -1;
    int64_t m_recStartMs = 0;
    float m_inHold = 0.0f;
    float m_outHold = 0.0f;
    int64_t m_lastMs = 0;
};

}

#endif
