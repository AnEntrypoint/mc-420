#include "gui.h"
#include "text_layout.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace aloop {

namespace {

constexpr float kLevelAmber = 1500.0f / 32768.0f;
constexpr float kLevelRed = 8000.0f / 32768.0f;
constexpr int kCellW = 48;
constexpr int kCellH = 20;
constexpr int kGridX = 6;
constexpr int kGridY = 48;
constexpr int kPanelX = 212;
constexpr int kPanelW = 102;

uint8_t transportColor(const DisplayStatus& s) {
    switch (s.transport) {
        case Transport::Recording: return kRed;
        case Transport::Playing: return kGreen;
        case Transport::Stopped: return kAmber;
        default: return kGrey;
    }
}

uint8_t levelColor(float level) {
    if (level >= kLevelRed) return kRed;
    if (level >= kLevelAmber) return kAmber;
    return kGreen;
}

float meterNorm(float peak) {
    if (peak <= 0.0f) return 0.0f;
    const float db = 20.0f * std::log10(peak);
    const float v = (db + 48.0f) / 48.0f;
    return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v);
}

float silentBelowMeter(float level) { return meterNorm(level) == 0.0f ? 0.0f : level; }

void positionText(const DisplayStatus& s, char* buf, size_t len) {
    buf[0] = 0;
    if (s.transport == Transport::Recording && s.phraseBeats == 0) snprintf(buf, len, "%.1fs", s.recSeconds);
    else if (s.phraseBeats > 0) snprintf(buf, len, "%d/%d", s.beat, s.phraseBeats);
}

void header(const DisplayStatus& s, Canvas& c) {
    const Font& L = largeFont();
    const Font& S = smallFont();
    c.fill(0, 0, kGuiWidth, 30, s.transport == Transport::Recording ? kRedDim : kPanel);
    char word[12], pos[16], bpm[16];
    transportWord(s, word, sizeof word);
    c.text(6, 2, word, L, 2, transportColor(s));
    positionText(s, pos, sizeof pos);
    c.text(104, 2, pos, L, 2, kText);
    if (s.bpm > 0.0) snprintf(bpm, sizeof bpm, "%.1f", s.bpm);
    else snprintf(bpm, sizeof bpm, "---");
    const int bw = Canvas::textWidth(bpm, L, 2);
    c.text(kGuiWidth - 6 - bw, 2, bpm, L, 2, s.bpm > 0.0 ? kText : kGrey);
    c.text(kGuiWidth - 6 - bw - 22, 19, "BPM", S, 1, kGrey);
}

void beatStrip(const DisplayStatus& s, Canvas& c) {
    const int y = 32, h = 12, x0 = 6, w = kGuiWidth - 12;
    if (s.alertLevel != AlertLevel::None) {
        const bool crit = s.alertLevel == AlertLevel::Critical;
        c.fill(0, y - 1, kGuiWidth, h + 2, crit ? kRed : kAmber);
        const int tw = Canvas::textWidth(s.alert, largeFont(), 1);
        c.text((kGuiWidth - tw) / 2, y, s.alert, largeFont(), 1, crit ? kWhite : kBlack);
        return;
    }
    const int n = s.phraseBeats > 64 ? 64 : s.phraseBeats;
    if (n <= 0) {
        c.fill(x0, y + h / 2 - 1, w, 2, kDim);
        return;
    }
    for (int i = 0; i < n; i++) {
        const int a = x0 + i * w / n, b = x0 + (i + 1) * w / n - 1;
        uint8_t col = kDim;
        if (i == s.beat - 1) col = i == 0 ? kAmber : kGreen;
        else if (i < s.beat - 1) col = kGreenDim;
        c.fill(a, y, b - a, h, col);
        if (i % 4 == 0) c.fill(a, y - 1, b - a, 1, kGrey);
    }
    const int px = x0 + (int)(s.phrase01 * (float)w);
    c.fill(px, y - 1, 1, h + 2, kWhite);
}

void looperCell(const DisplayStatus& s, Canvas& c, int i) {
    const int row = 4 - i / 4, col = i % 4;
    const int x = kGridX + col * (kCellW + 2), y = kGridY + row * (kCellH + 2);
    const LooperCell& l = s.loopers[i];
    char num[4];
    snprintf(num, sizeof num, "%d", i + 1);
    const Font& S = smallFont();
    switch (l.state) {
        case LooperState::Recording:
            c.fill(x, y, kCellW, kCellH, s.blink ? kRed : kRedDim);
            c.text(x + 3, y + 3, num, S, 1, kWhite);
            c.text(x + kCellW - 21, y + 3, "REC", S, 1, kWhite);
            break;
        case LooperState::Playing: {
            c.fill(x, y, kCellW, kCellH, kGreenDim);
            c.frame(x, y, kCellW, kCellH, kGreen);
            c.text(x + 3, y + 3, num, S, 1, kText);
            const int lh = (int)(meterNorm(l.level) * (float)(kCellH - 6));
            c.fill(x + kCellW - 6, y + kCellH - 3 - lh, 3, lh, levelColor(l.level));
            c.fill(x + 2, y + kCellH - 4, (int)(l.progress * (float)(kCellW - 10)), 2, kWhite);
            break;
        }
        case LooperState::Stopped:
            c.fill(x, y, kCellW, kCellH, kAmberDim);
            c.frame(x, y, kCellW, kCellH, kAmber);
            c.text(x + 3, y + 3, num, S, 1, kAmber);
            c.fill(x + 2, y + kCellH - 4, (int)(l.progress * (float)(kCellW - 10)), 2, kGrey);
            break;
        default:
            c.frame(x, y, kCellW, kCellH, kDim);
            c.text(x + 3, y + 3, num, S, 1, kGrey);
            break;
    }
}

void chip(Canvas& c, int x, int y, int w, const char* label, bool on, uint8_t onColor) {
    if (on) {
        c.fill(x, y, w, 11, onColor);
        c.text(x + (w - Canvas::textWidth(label, smallFont(), 1)) / 2, y + 2, label, smallFont(), 1, kBlack);
    } else {
        c.frame(x, y, w, 11, kDim);
        c.text(x + (w - Canvas::textWidth(label, smallFont(), 1)) / 2, y + 2, label, smallFont(), 1, kGrey);
    }
}

void meter(Canvas& c, int y, const char* label, float peak) {
    c.text(kPanelX, y, label, smallFont(), 1, kGrey);
    const int x = kPanelX + 20, w = kPanelW - 20;
    c.fill(x, y, w, 7, kDim);
    const int fw = (int)(meterNorm(peak) * (float)w);
    const int g = w * 3 / 4, a = w * 15 / 16;
    c.fill(x, y, fw < g ? fw : g, 7, kGreen);
    if (fw > g) c.fill(x + g, y, (fw < a ? fw : a) - g, 7, kAmber);
    if (fw > a) c.fill(x + a, y, fw - a, 7, kRed);
}

void panel(const DisplayStatus& s, Canvas& c) {
    static const char* const kBanks[3] = {"DUB", "GUITAR", "LOFI"};
    for (int b = 0; b < 3; b++) chip(c, kPanelX, kGridY + b * 12, kPanelW, kBanks[b], s.fxBank == b, kCyan);
    const int cw = (kPanelW - 2) / 2, x2 = kPanelX + cw + 2;
    int y = kGridY + 40;
    chip(c, kPanelX, y, cw, "GRAN", s.granulator, kViolet);
    chip(c, x2, y, cw, "SYNTH", s.synth, kBlue);
    y += 12;
    chip(c, kPanelX, y, cw, "SHIFT", s.shift, kOrange);
    chip(c, x2, y, cw, s.muted ? "MUTE" : "LIVE", true, s.muted ? kRed : kGreen);
    y += 12;
    chip(c, kPanelX, y, cw, s.inputRec[0] ? "IN1 REC" : "IN1 THRU", s.inputRec[0], kGreen);
    chip(c, x2, y, cw, s.inputRec[1] ? "IN2 REC" : "IN2 THRU", s.inputRec[1], kGreen);
    y += 12;
    chip(c, kPanelX, y, cw, s.quantAll ? "Q ALL" : "Q LIST", s.quantAll, kAmber);
    chip(c, x2, y, cw, "USB REC", s.usbRec, kRed);
    meter(c, 140, "IN", s.inLevel);
    meter(c, 150, "OUT", s.outLevel);
}

void footer(const DisplayStatus& s, Canvas& c) {
    const Font& S = smallFont();
    c.fill(0, 163, kGuiWidth, 17, kPanel);
    char buf[32];
    snprintf(buf, sizeof buf, "CPU %d%%", (int)s.cpuPct);
    c.text(6, 168, buf, S, 1, s.cpuPct >= 90.0f ? kRed : kText);
    snprintf(buf, sizeof buf, "XRUN %llu", (unsigned long long)s.xruns);
    c.text(72, 168, buf, S, 1, s.xruns ? kAmber : kText);
    snprintf(buf, sizeof buf, "MEM %d%%", (int)s.poolFreePct);
    c.text(150, 168, buf, S, 1, s.poolFreePct < 5.0f ? kRed : kText);
    if (s.linkPeers > 0) snprintf(buf, sizeof buf, "LINK %d", s.linkPeers);
    else snprintf(buf, sizeof buf, "LINK -");
    c.text(222, 168, buf, S, 1, s.linkPeers > 0 ? kCyan : kGrey);
    snprintf(buf, sizeof buf, "%d LOOPS", s.loopsWithContent);
    c.text(kGuiWidth - 6 - Canvas::textWidth(buf, S, 1), 168, buf, S, 1, kGrey);
}

}

DisplayStatus onScreen(const DisplayStatus& s) {
    DisplayStatus v = s;
    bool anyRecording = false;
    for (LooperCell& l : v.loopers) {
        if (l.state == LooperState::Recording) anyRecording = true;
        l.level = l.state == LooperState::Playing ? silentBelowMeter(l.level) : 0.0f;
        if (l.state != LooperState::Playing && l.state != LooperState::Stopped) l.progress = 0.0f;
    }
    v.blink = anyRecording && s.blink;
    if (!(v.transport == Transport::Recording && v.phraseBeats == 0)) v.recSeconds = 0.0f;
    if (v.bpm > 0.0) {
        char shown[32];
        snprintf(shown, sizeof shown, "%.1f", v.bpm);
        v.bpm = std::strtod(shown, nullptr);
    }
    v.inLevel = silentBelowMeter(v.inLevel);
    v.outLevel = silentBelowMeter(v.outLevel);
    v.cpuPct = std::trunc(v.cpuPct);
    v.poolFreePct = std::trunc(v.poolFreePct);
    const size_t alertLen = strnlen(v.alert, sizeof v.alert);
    std::memset(v.alert + alertLen, 0, sizeof v.alert - alertLen);
    return v;
}

void drawGui(const DisplayStatus& s, Canvas& c) {
    c.clear(kBlack);
    header(s, c);
    beatStrip(s, c);
    for (int i = 0; i < DisplayStatus::kLoopers; i++) looperCell(s, c, i);
    panel(s, c);
    footer(s, c);
}

void drawCompact(const DisplayStatus& s, Canvas& c) {
    const Font& L = largeFont();
    const Font& S = smallFont();
    const int w = c.width();
    c.clear(kBlack);
    char word[12], pos[16], bpm[16] = "";
    transportWord(s, word, sizeof word);
    c.text(0, 1, word, L, 1, kWhite);
    if (s.bpm > 0.0) snprintf(bpm, sizeof bpm, "%.1f", s.bpm);
    c.text(w - Canvas::textWidth(bpm, S, 1), 0, bpm, S, 1, kWhite);
    positionText(s, pos, sizeof pos);
    c.text(w - Canvas::textWidth(pos, S, 1), 8, pos, S, 1, kWhite);
    const bool tall = c.height() >= 64;
    const int barY = 17, barH = tall ? 8 : 6;
    c.frame(0, barY, w, barH, kWhite);
    c.fill(1, barY + 1, (int)(s.phrase01 * (float)(w - 2)), barH - 2, kWhite);
    const int cols = w / 6;
    if (!tall) {
        c.text(0, 25, statusTokens(s, cols).c_str(), S, 1, kWhite);
        return;
    }
    for (int i = 0; i < DisplayStatus::kLoopers; i++) {
        const int x = 4 + (i % 10) * 12, y = 27 + (i / 10) * 10;
        const LooperState st = s.loopers[i].state;
        if (st == LooperState::Playing || (st == LooperState::Recording && s.blink)) c.fill(x, y, 11, 8, kWhite);
        else if (st == LooperState::Stopped || st == LooperState::Recording) c.frame(x, y, 11, 8, kWhite);
        else c.fill(x + 5, y + 3, 1, 2, kWhite);
    }
    const std::string line = statusTokens(s, cols);
    if (s.alertLevel != AlertLevel::None) {
        c.fill(0, 47, w, 9, kWhite);
        c.text(1, 48, line.c_str(), S, 1, kBlack);
    } else {
        c.text(0, 48, line.c_str(), S, 1, kWhite);
    }
    char foot[32];
    snprintf(foot, sizeof foot, "CPU%d%% XRUN%llu", (int)s.cpuPct, (unsigned long long)s.xruns);
    c.text(0, 57, foot, S, 1, kWhite);
}

}
