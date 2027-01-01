#include "status.h"

#include <cmath>
#include <cstdio>
#include <cstring>

namespace aloop {

namespace {
constexpr int64_t kStallMs = 1000;
constexpr int64_t kXrunShowMs = 5000;
constexpr int64_t kExhaustedShowMs = 10000;
constexpr int64_t kPeerLostShowMs = 10000;
constexpr float kPoolLowPct = 5.0f;
constexpr float kCpuWarnPct = 90.0f;
constexpr float kMeterFallPerSecond = 1.5f;

float clamp01(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }

void setAlert(DisplayStatus& s, AlertLevel level, const char* text) {
    if (s.alertLevel >= level) return;
    s.alertLevel = level;
    snprintf(s.alert, sizeof s.alert, "%s", text);
}
}

constexpr size_t kDisplayStatusBytesCompared = 360;
static_assert(sizeof(DisplayStatus) == kDisplayStatusBytesCompared,
              "a DisplayStatus field was added or changed: compare it in operator== and reduce it in onScreen()");

bool operator==(const LooperCell& a, const LooperCell& b) {
    return a.state == b.state && a.level == b.level && a.progress == b.progress;
}

bool operator==(const DisplayStatus& a, const DisplayStatus& b) {
    for (int i = 0; i < DisplayStatus::kLoopers; i++)
        if (!(a.loopers[i] == b.loopers[i])) return false;
    return a.transport == b.transport && a.recLooper == b.recLooper && a.recSeconds == b.recSeconds &&
           a.loopsWithContent == b.loopsWithContent && a.bpm == b.bpm && a.beat == b.beat && a.phraseBeats == b.phraseBeats &&
           a.phrase01 == b.phrase01 && a.fxBank == b.fxBank && a.granulator == b.granulator && a.synth == b.synth && a.keyHarmony == b.keyHarmony && a.barsToTheDrop == b.barsToTheDrop &&
           a.shift == b.shift && a.muted == b.muted && a.usbRec == b.usbRec && a.quantAll == b.quantAll &&
           a.inputRec[0] == b.inputRec[0] && a.inputRec[1] == b.inputRec[1] && a.linkPeers == b.linkPeers &&
           a.inLevel == b.inLevel && a.outLevel == b.outLevel && a.cpuPct == b.cpuPct && a.xruns == b.xruns &&
           a.poolFreePct == b.poolFreePct && a.alertLevel == b.alertLevel &&
           std::strncmp(a.alert, b.alert, sizeof a.alert) == 0 && a.blink == b.blink && a.pulse == b.pulse;
}

const char* fxBankName(int bank) {
    switch (bank) {
        case 1: return "BUILD";
        case 2: return "CLOUD";
        default: return "DUB";
    }
}

const char* transportWord(const DisplayStatus& s, char* buf, int len) {
    switch (s.transport) {
        case Transport::Recording: snprintf(buf, (size_t)len, "REC%d", s.recLooper + 1); break;
        case Transport::Playing:
            if (s.barsToTheDrop > 9) snprintf(buf, (size_t)len, "DROP");
            else if (s.barsToTheDrop > 0) snprintf(buf, (size_t)len, "DROP%d", s.barsToTheDrop);
            else snprintf(buf, (size_t)len, "PLAY");
            break;
        case Transport::Stopped: snprintf(buf, (size_t)len, "STOP"); break;
        default: snprintf(buf, (size_t)len, "EMPTY"); break;
    }
    return buf;
}

DisplayStatus StatusTracker::update(const AudioThread::Telemetry& t, int sampleRate, int64_t nowMs) {
    DisplayStatus s;
    const float sr = sampleRate > 0 ? (float)sampleRate : 48000.0f;
    const float dt = m_seen ? (float)(nowMs - m_lastMs) * 0.001f : 0.0f;
    m_lastMs = nowMs;

    if (!m_seen || t.audioSampleCount != m_lastSamples) {
        m_lastSamples = t.audioSampleCount;
        m_samplesChangedMs = nowMs;
    }
    if (m_seen && t.xruns > m_lastXruns) m_xrunMs = nowMs;
    m_lastXruns = t.xruns;
    if (m_seen && t.poolExhausted > m_lastExhausted) m_exhaustedMs = nowMs;
    m_lastExhausted = t.poolExhausted;
    if (m_seen && m_lastPeers > 0 && t.linkPeers == 0) m_peerLostMs = nowMs;
    m_lastPeers = t.linkPeers;
    m_seen = true;

    int rec = -1;
    bool anyPlaying = false;
    for (int i = 0; i < DisplayStatus::kLoopers; i++) {
        LooperCell& c = s.loopers[i];
        const float wrap = t.looperWrapLen[i];
        c.level = clamp01(t.looperLevel[i]);
        c.progress = wrap > 1.0f ? clamp01(t.looperReadPos[i] / wrap) : 0.0f;
        if (t.looperRec[i]) {
            c.state = LooperState::Recording;
            if (rec < 0) rec = i;
        } else if (t.looperHasContent[i]) {
            c.state = t.looperPlay[i] ? LooperState::Playing : LooperState::Stopped;
            if (t.looperPlay[i]) anyPlaying = true;
        }
        if (c.state != LooperState::Empty) s.loopsWithContent++;
    }
    if (rec != m_recLooper) {
        m_recLooper = rec;
        m_recStartMs = nowMs;
    }
    s.recLooper = rec;
    if (rec >= 0) {
        s.transport = Transport::Recording;
        s.recSeconds = t.looperWriteIdx[rec] > 0.0f ? t.looperWriteIdx[rec] / sr : (float)(nowMs - m_recStartMs) * 0.001f;
    } else if (anyPlaying) {
        s.transport = Transport::Playing;
    } else if (s.loopsWithContent > 0) {
        s.transport = Transport::Stopped;
    }

    s.bpm = t.bpm > 1.0 ? t.bpm : 0.0;
    s.phraseBeats = t.recordedBeats >= 1.0f ? (int)std::lround(t.recordedBeats) : 0;
    if (s.phraseBeats > 0) {
        const float phase = t.masterPhaseBeats < 0.0f ? 0.0f : t.masterPhaseBeats;
        s.beat = (int)phase % s.phraseBeats + 1;
        s.phrase01 = clamp01(phase / (float)s.phraseBeats);
    }

    s.fxBank = (int)std::lround(t.fxBank);
    s.granulator = t.granulatorOn;
    s.synth = t.synthEngaged;
    s.keyHarmony = (int)t.keyHarmony;
    s.barsToTheDrop = (int)t.barsToTheDrop;
    s.shift = t.monitorMode;
    s.muted = t.sustainGate < 0.5f;
    s.usbRec = t.usbRecording;
    s.quantAll = t.quantAllBeats > 0.5f;
    s.inputRec[0] = t.inputRecordable[0] > 0.5f;
    s.inputRec[1] = t.inputRecordable[1] > 0.5f;
    s.linkPeers = t.linkPeers;

    const float fall = kMeterFallPerSecond * dt;
    m_inHold = t.inPeak > m_inHold - fall ? t.inPeak : m_inHold - fall;
    m_outHold = t.outPeak > m_outHold - fall ? t.outPeak : m_outHold - fall;
    s.inLevel = clamp01(m_inHold);
    s.outLevel = clamp01(m_outHold);

    for (float c : t.coreBusyPct) if (c > s.cpuPct) s.cpuPct = c;
    s.xruns = t.xruns;
    s.poolFreePct = t.poolChunks ? 100.0f * (float)t.poolFreeChunks / (float)t.poolChunks : 100.0f;
    s.blink = ((nowMs / 250) & 1) == 0;

    char buf[24];
    if (nowMs - m_samplesChangedMs > kStallMs) setAlert(s, AlertLevel::Critical, "NO AUDIO");
    if (nowMs - m_exhaustedMs < kExhaustedShowMs || (t.poolChunks && s.poolFreePct < kPoolLowPct))
        setAlert(s, AlertLevel::Critical, "MEMORY FULL");
    if (nowMs - m_xrunMs < kXrunShowMs) {
        snprintf(buf, sizeof buf, "XRUN %llu", (unsigned long long)t.xruns);
        setAlert(s, AlertLevel::Warn, buf);
    }
    if (s.cpuPct >= kCpuWarnPct) {
        snprintf(buf, sizeof buf, "CPU %d%%", (int)s.cpuPct);
        setAlert(s, AlertLevel::Warn, buf);
    }
    if (nowMs - m_peerLostMs < kPeerLostShowMs) setAlert(s, AlertLevel::Warn, "LINK LOST");
    return s;
}

}
