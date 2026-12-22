#ifndef ALOOP_DISPLAY_GUI_H
#define ALOOP_DISPLAY_GUI_H

#include "canvas.h"
#include "status.h"

namespace aloop {

constexpr int kGuiWidth = 320;
constexpr int kGuiHeight = 180;

DisplayStatus onScreen(const DisplayStatus& s);

void drawGui(const DisplayStatus& s, Canvas& c);
void drawCompact(const DisplayStatus& s, Canvas& c);

}

#endif
