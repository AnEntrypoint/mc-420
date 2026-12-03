#ifndef ALOOP_DISPLAY_TEXT_LAYOUT_H
#define ALOOP_DISPLAY_TEXT_LAYOUT_H

#include "status.h"

#include <cstdint>
#include <string>
#include <vector>

namespace aloop {

constexpr uint8_t kGlyphBarBase = 1;
constexpr uint8_t kGlyphFull = 5;
constexpr uint8_t kGlyphHollow = 6;
constexpr int kTextGlyphCount = 8;

void textGlyphRows(int slot, uint8_t rows[8]);

std::string statusTokens(const DisplayStatus& s, int cols);

std::vector<std::string> layoutText(const DisplayStatus& s, int cols, int rows);

}

#endif
