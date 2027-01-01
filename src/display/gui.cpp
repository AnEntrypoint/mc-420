#include "gui.h"
#include "text_layout.h"
#include "../control/key_harmony.h"

#include <algorithm>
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
constexpr int kMeterW = kPanelW - 20;
constexpr int kStripW = kGuiWidth - 12;
constexpr int kStripMostBeats = 64;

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
    else if (s.phraseBeats > 0 && s.beat > 0) snprintf(buf, len, "%d/%d", s.beat, s.phraseBeats);
    else if (s.phraseBeats > 0) snprintf(buf, len, "-/%d", s.phraseBeats);
}

template <size_t N>
void copyText(char (&to)[N], const char* from) {
    const size_t length = strnlen(from, N - 1);
    std::memcpy(to, from, length);
    std::memset(to + length, 0, N - length);
}

HeaderLook headerLook(const DisplayStatus& s) {
    HeaderLook l;
    char text[24];
    l.transport = s.transport;
    copyText(l.word, transportWord(s, text, sizeof text));
    positionText(s, text, sizeof text);
    copyText(l.position, text);
    if (s.bpm > 0.0) snprintf(text, sizeof text, "%.1f", s.bpm);
    else snprintf(text, sizeof text, "---");
    copyText(l.bpm, text);
    return l;
}

void drawHeader(const DisplayStatus& s, const HeaderLook& l, Canvas& c) {
    const Font& L = largeFont();
    const Font& S = smallFont();
    c.fill(0, 0, kGuiWidth, 30, s.transport == Transport::Recording ? kRedDim : kPanel);
    c.text(6, 2, l.word, L, 2, transportColor(s));
    c.text(104, 2, l.position, L, 2, kText);
    const int bw = Canvas::textWidth(l.bpm, L, 2);
    c.text(kGuiWidth - 6 - bw, 2, l.bpm, L, 2, s.bpm > 0.0 ? kText : kGrey);
    c.text(kGuiWidth - 6 - bw - 22, 19, "BPM", S, 1, kGrey);
}

StripLook stripLook(const DisplayStatus& s) {
    StripLook l;
    l.alertLevel = s.alertLevel;
    if (s.alertLevel != AlertLevel::None) {
        copyText(l.alert, s.alert);
        return l;
    }
    l.beats = s.phraseBeats > kStripMostBeats ? kStripMostBeats : s.phraseBeats;
    if (l.beats <= 0) return l;
    l.beat = s.beat;
    l.pulse = s.pulse;
    l.playheadPx = (int)(s.phrase01 * (float)kStripW);
    return l;
}

void drawStrip(const StripLook& l, Canvas& c) {
    const int y = 32, h = 12, x0 = 6, w = kStripW;
    c.fill(0, y - 1, kGuiWidth, h + 2, kBlack);
    if (l.alertLevel != AlertLevel::None) {
        const bool crit = l.alertLevel == AlertLevel::Critical;
        c.fill(0, y - 1, kGuiWidth, h + 2, crit ? kRed : kAmber);
        const int tw = Canvas::textWidth(l.alert, largeFont(), 1);
        c.text((kGuiWidth - tw) / 2, y, l.alert, largeFont(), 1, crit ? kWhite : kBlack);
        return;
    }
    const int n = l.beats;
    if (n <= 0) {
        c.fill(x0, y + h / 2 - 1, w, 2, kDim);
        return;
    }
    for (int i = 0; i < n; i++) {
        const int a = x0 + i * w / n, b = x0 + (i + 1) * w / n - 1;
        uint8_t col = kDim;
        if (i == l.beat - 1) col = l.pulse ? kWhite : (i == 0 ? kAmber : kGreen);
        else if (i < l.beat - 1) col = kGreenDim;
        c.fill(a, y, b - a, h, col);
        if (i % 4 == 0) c.fill(a, y - 1, b - a, 1, kGrey);
    }
    if (l.beat > 0) c.fill(x0 + l.playheadPx, y - 1, 1, h + 2, kWhite);
}

CellLook cellLook(const DisplayStatus& s, int i) {
    const LooperCell& cell = s.loopers[i];
    CellLook l;
    l.state = cell.state;
    if (cell.state == LooperState::Recording) l.blink = s.blink;
    if (cell.state == LooperState::Playing) {
        l.levelPx = (int)(meterNorm(cell.level) * (float)(kCellH - 6));
        l.levelColor = l.levelPx > 0 ? levelColor(cell.level) : (uint8_t)kBlack;
    }
    if (cell.state == LooperState::Playing || cell.state == LooperState::Stopped)
        l.progressPx = (int)(cell.progress * (float)(kCellW - 10));
    return l;
}

void drawCell(const CellLook& l, Canvas& c, int i) {
    const int row = 4 - i / 4, col = i % 4;
    const int x = kGridX + col * (kCellW + 2), y = kGridY + row * (kCellH + 2);
    char num[4];
    snprintf(num, sizeof num, "%d", i + 1);
    const Font& S = smallFont();
    switch (l.state) {
        case LooperState::Recording:
            c.fill(x, y, kCellW, kCellH, l.blink ? kRed : kRedDim);
            c.text(x + 3, y + 3, num, S, 1, kWhite);
            c.text(x + kCellW - 21, y + 3, "REC", S, 1, kWhite);
            break;
        case LooperState::Playing:
            c.fill(x, y, kCellW, kCellH, kGreenDim);
            c.frame(x, y, kCellW, kCellH, kGreen);
            c.text(x + 3, y + 3, num, S, 1, kText);
            c.fill(x + kCellW - 6, y + kCellH - 3 - l.levelPx, 3, l.levelPx, l.levelColor);
            c.fill(x + 2, y + kCellH - 4, l.progressPx, 2, kWhite);
            break;
        case LooperState::Stopped:
            c.fill(x, y, kCellW, kCellH, kAmberDim);
            c.frame(x, y, kCellW, kCellH, kAmber);
            c.text(x + 3, y + 3, num, S, 1, kAmber);
            c.fill(x + 2, y + kCellH - 4, l.progressPx, 2, kGrey);
            break;
        default:
            c.fill(x, y, kCellW, kCellH, kBlack);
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

int meterPx(float peak) { return (int)(meterNorm(peak) * (float)kMeterW); }

void meter(Canvas& c, int y, const char* label, int fw) {
    c.text(kPanelX, y, label, smallFont(), 1, kGrey);
    const int x = kPanelX + 20, w = kMeterW;
    c.fill(x, y, w, 7, kDim);
    const int g = w * 3 / 4, a = w * 15 / 16;
    c.fill(x, y, fw < g ? fw : g, 7, kGreen);
    if (fw > g) c.fill(x + g, y, (fw < a ? fw : a) - g, 7, kAmber);
    if (fw > a) c.fill(x + a, y, fw - a, 7, kRed);
}

PanelLook panelLook(const DisplayStatus& s) {
    PanelLook l;
    l.fxBank = s.fxBank;
    l.keyHarmony = s.keyHarmony;
    const bool flags[] = {s.granulator, s.synth, s.shift, s.muted, s.inputRec[0], s.inputRec[1], s.quantAll, s.usbRec};
    for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) l.flags |= flags[i] ? 1u << i : 0u;
    l.inPx = meterPx(s.inLevel);
    l.outPx = meterPx(s.outLevel);
    return l;
}

void drawPanel(const DisplayStatus& s, const PanelLook& l, Canvas& c) {
    c.fill(kPanelX, kGridY, kPanelW, 110, kBlack);
    static const char* const kBanks[3] = {"DUB", "BUILD", "CLOUD"};
    const HarmonyNames harmony = harmonyNames(s.keyHarmony);
    if (harmony.any()) {
        chip(c, kPanelX, kGridY, kPanelW, kBanks[std::clamp(s.fxBank, 0, 2)], true, kCyan);
        chip(c, kPanelX, kGridY + 12, kPanelW, harmony.scale[0] ? harmony.scale : "SCALE", harmony.scale[0], kRed);
        chip(c, kPanelX, kGridY + 24, kPanelW, harmony.chord[0] ? harmony.chord : "CHORD", harmony.chord[0], kGreen);
    } else {
        for (int b = 0; b < 3; b++) chip(c, kPanelX, kGridY + b * 12, kPanelW, kBanks[b], s.fxBank == b, kCyan);
    }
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
    meter(c, 140, "IN", l.inPx);
    meter(c, 150, "OUT", l.outPx);
}

FooterLook footerLook(const DisplayStatus& s) {
    FooterLook l;
    l.cpu = (int)s.cpuPct;
    l.memory = (int)s.poolFreePct;
    l.memoryLow = s.poolFreePct < 5.0f;
    l.xruns = s.xruns;
    l.peers = s.linkPeers;
    l.loops = s.loopsWithContent;
    return l;
}

void drawFooter(const FooterLook& l, Canvas& c) {
    const Font& S = smallFont();
    c.fill(0, 163, kGuiWidth, 17, kPanel);
    char buf[32];
    snprintf(buf, sizeof buf, "CPU %d%%", l.cpu);
    c.text(6, 168, buf, S, 1, l.cpu >= 90 ? kRed : kText);
    snprintf(buf, sizeof buf, "XRUN %llu", (unsigned long long)l.xruns);
    c.text(72, 168, buf, S, 1, l.xruns ? kAmber : kText);
    snprintf(buf, sizeof buf, "MEM %d%%", l.memory);
    c.text(150, 168, buf, S, 1, l.memoryLow ? kRed : kText);
    if (l.peers > 0) snprintf(buf, sizeof buf, "LINK %d", l.peers);
    else snprintf(buf, sizeof buf, "LINK -");
    c.text(222, 168, buf, S, 1, l.peers > 0 ? kCyan : kGrey);
    snprintf(buf, sizeof buf, "%d LOOPS", l.loops);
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
    v.barsToTheDrop = v.transport == Transport::Playing ? std::min(v.barsToTheDrop, 10) : 0;
    v.inLevel = silentBelowMeter(v.inLevel);
    v.outLevel = silentBelowMeter(v.outLevel);
    v.cpuPct = std::trunc(v.cpuPct);
    v.poolFreePct = std::trunc(v.poolFreePct);
    const size_t alertLen = strnlen(v.alert, sizeof v.alert);
    std::memset(v.alert + alertLen, 0, sizeof v.alert - alertLen);
    return v;
}

bool GuiPainter::paint(const DisplayStatus& s, Canvas& c) {
    bool changed = !m_painted;
    if (!m_painted) c.clear(kBlack);
    const auto repaint = [&](auto& shown, const auto& wanted, auto draw) {
        if (m_painted && shown == wanted) return;
        draw();
        shown = wanted;
        changed = true;
    };
    const HeaderLook header = headerLook(s);
    repaint(m_header, header, [&] { drawHeader(s, header, c); });
    const StripLook strip = stripLook(s);
    repaint(m_strip, strip, [&] { drawStrip(strip, c); });
    for (int i = 0; i < DisplayStatus::kLoopers; i++) {
        const CellLook cell = cellLook(s, i);
        repaint(m_cells[i], cell, [&] { drawCell(cell, c, i); });
    }
    const PanelLook panel = panelLook(s);
    repaint(m_panel, panel, [&] { drawPanel(s, panel, c); });
    const FooterLook footer = footerLook(s);
    repaint(m_footer, footer, [&] { drawFooter(footer, c); });
    m_painted = true;
    return changed;
}

void drawGui(const DisplayStatus& s, Canvas& c) { GuiPainter().paint(s, c); }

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
    if (s.pulse) c.fill(w - 44, 2, 11, 11, kWhite);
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
