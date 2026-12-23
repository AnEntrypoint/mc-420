#ifndef ALOOP_DISPLAY_GUI_H
#define ALOOP_DISPLAY_GUI_H

#include "canvas.h"
#include "status.h"

#include <cstdint>
#include <cstring>

namespace aloop {

constexpr int kGuiWidth = 320;
constexpr int kGuiHeight = 180;

struct HeaderLook {
    Transport transport = Transport::Empty;
    char word[12] = {};
    char position[16] = {};
    char bpm[16] = {};
    bool operator==(const HeaderLook& o) const {
        return transport == o.transport && !std::strcmp(word, o.word) && !std::strcmp(position, o.position) && !std::strcmp(bpm, o.bpm);
    }
};

struct StripLook {
    AlertLevel alertLevel = AlertLevel::None;
    char alert[24] = {};
    int beats = 0, beat = 0, playheadPx = 0;
    bool pulse = false;
    bool operator==(const StripLook& o) const {
        return alertLevel == o.alertLevel && !std::strcmp(alert, o.alert) && beats == o.beats && beat == o.beat && playheadPx == o.playheadPx &&
               pulse == o.pulse;
    }
};

struct CellLook {
    LooperState state = LooperState::Empty;
    bool blink = false;
    int levelPx = 0, progressPx = 0;
    uint8_t levelColor = 0;
    bool operator==(const CellLook& o) const {
        return state == o.state && blink == o.blink && levelPx == o.levelPx && progressPx == o.progressPx && levelColor == o.levelColor;
    }
};

struct PanelLook {
    int fxBank = 0, inPx = 0, outPx = 0;
    int keyHarmony = 0;
    uint32_t flags = 0;
    bool operator==(const PanelLook& o) const { return fxBank == o.fxBank && keyHarmony == o.keyHarmony && inPx == o.inPx && outPx == o.outPx && flags == o.flags; }
};

struct FooterLook {
    int cpu = 0, memory = 0, peers = 0, loops = 0;
    bool memoryLow = false;
    uint64_t xruns = 0;
    bool operator==(const FooterLook& o) const {
        return cpu == o.cpu && memory == o.memory && peers == o.peers && loops == o.loops && memoryLow == o.memoryLow && xruns == o.xruns;
    }
};

class GuiPainter {
public:
    bool paint(const DisplayStatus& s, Canvas& c);

private:
    bool m_painted = false;
    HeaderLook m_header;
    StripLook m_strip;
    CellLook m_cells[DisplayStatus::kLoopers];
    PanelLook m_panel;
    FooterLook m_footer;
};

DisplayStatus onScreen(const DisplayStatus& s);

void drawGui(const DisplayStatus& s, Canvas& c);
void drawCompact(const DisplayStatus& s, Canvas& c);

}

#endif
