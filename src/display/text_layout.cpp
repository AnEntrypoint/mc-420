#include "text_layout.h"
#include "../control/key_harmony.h"

#include <cstdio>
#include <cstring>

namespace aloop {

void textGlyphRows(int slot, uint8_t rows[8]) {
    for (int r = 0; r < 8; r++) rows[r] = 0;
    if (slot >= kGlyphBarBase && slot <= kGlyphFull) {
        const int n = slot - kGlyphBarBase + 1;
        const uint8_t mask = (uint8_t)((0x3E0 >> n) & 0x1F);
        for (int r = 0; r < 8; r++) rows[r] = mask;
    } else if (slot == kGlyphHollow) {
        rows[1] = 0x1F;
        for (int r = 2; r < 6; r++) rows[r] = 0x11;
        rows[6] = 0x1F;
    }
}

namespace {

void put(std::string& line, int col, const char* text) {
    for (int i = 0; text[i] && col + i < (int)line.size(); i++)
        if (col + i >= 0) line[(size_t)(col + i)] = text[i];
}

std::string bar(float v, int width) {
    std::string out((size_t)width, '-');
    const int units = (int)(v * (float)(width * 5) + 0.5f);
    for (int i = 0; i < width; i++) {
        const int fill = units - i * 5;
        if (fill >= 5) out[(size_t)i] = (char)kGlyphFull;
        else if (fill > 0) out[(size_t)i] = (char)(kGlyphBarBase + fill - 1);
    }
    return out;
}

std::string header(const DisplayStatus& s, int cols) {
    std::string line((size_t)cols, ' ');
    char word[12], pos[24] = "", bpm[12] = "";
    transportWord(s, word, sizeof word);
    put(line, 0, word);
    if (s.transport == Transport::Recording && s.phraseBeats == 0)
        snprintf(pos, sizeof pos, "%.1fs", s.recSeconds);
    else if (s.phraseBeats > 0 && s.beat > 0)
        snprintf(pos, sizeof pos, "%d/%d", s.beat, s.phraseBeats);
    else if (s.phraseBeats > 0)
        snprintf(pos, sizeof pos, "-/%d", s.phraseBeats);
    if (s.bpm > 0.0) snprintf(bpm, sizeof bpm, "%.1f", s.bpm);
    const int posCol = (int)strlen(word) + 1 > 6 ? (int)strlen(word) + 1 : 6;
    const int bpmCol = cols - (int)strlen(bpm);
    if (pos[0] && posCol + (int)strlen(pos) <= cols) {
        put(line, posCol, pos);
        if (s.pulse) line[(size_t)posCol - 1] = (char)kGlyphFull;
    }
    if (bpm[0] && bpmCol > posCol + (int)strlen(pos)) put(line, bpmCol, bpm);
    return line;
}

}

static std::string harmonyToken(const DisplayStatus& s, int cols) {
    const HarmonyNames names = harmonyNames(s.keyHarmony);
    if (!names.scale[0] || !names.chord[0]) return names.scale[0] ? names.scale : names.chord;
    const std::string both = std::string(names.scale) + " + " + names.chord;
    if ((int)both.size() <= cols) return both;
    return s.beat % 2 ? names.chord : names.scale;
}

std::string statusTokens(const DisplayStatus& s, int cols) {
    std::string out;
    auto add = [&](const char* t) {
        if (!out.empty()) out += ' ';
        out += t;
    };
    if (s.alertLevel != AlertLevel::None) {
        out = "! ";
        out += s.alert;
    } else {
        const std::string harmony = harmonyToken(s, cols);
        if (!harmony.empty()) add(harmony.c_str());
        add(fxBankName(s.fxBank));
        if (s.muted) add("MUTE");
        if (s.granulator) add("GRAN");
        if (s.synth) add("SYNTH");
        if (s.shift) add("SHIFT");
        if (!s.inputRec[0]) add("1:THRU");
        if (!s.inputRec[1]) add("2:THRU");
        if (s.quantAll) add("ALL");
        if (s.usbRec) add("USB");
        char link[8];
        snprintf(link, sizeof link, "L%d", s.linkPeers);
        if (s.linkPeers > 0) add(link);
    }
    out.resize((size_t)cols, ' ');
    return out;
}

namespace {

char laneChar(const DisplayStatus& s, int i) {
    switch (s.loopers[i].state) {
        case LooperState::Recording: return s.blink ? 'R' : (char)kGlyphFull;
        case LooperState::Playing: return (char)kGlyphFull;
        case LooperState::Stopped: return (char)kGlyphHollow;
        default: return '.';
    }
}

std::string lanes(const DisplayStatus& s, int cols) {
    std::string out((size_t)cols, ' ');
    const int n = cols < DisplayStatus::kLoopers ? cols : DisplayStatus::kLoopers;
    for (int i = 0; i < n; i++) out[(size_t)i] = laneChar(s, i);
    return out;
}

}

std::vector<std::string> layoutText(const DisplayStatus& s, int cols, int rows) {
    std::vector<std::string> out((size_t)rows, std::string((size_t)cols, ' '));
    if (rows < 1 || cols < 8) return out;
    out[0] = header(s, cols);
    if (rows == 1) return out;
    if (rows < 4) {
        if (s.alertLevel != AlertLevel::None) {
            out[1] = statusTokens(s, cols);
        } else {
            const int bw = cols * 3 / 8;
            out[1] = bar(s.phrase01, bw) + " " + statusTokens(s, cols - bw - 1);
        }
        if (rows == 3) out[2] = lanes(s, cols);
        return out;
    }
    out[1] = bar(s.phrase01, cols);
    out[2] = lanes(s, cols);
    out[3] = statusTokens(s, cols);
    return out;
}

}
