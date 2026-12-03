#ifndef ALOOP_DISPLAY_CANVAS_H
#define ALOOP_DISPLAY_CANVAS_H

#include <cstdint>
#include <vector>

namespace aloop {

enum Color : uint8_t {
    kBlack, kPanel, kDim, kGrey, kText, kWhite,
    kRed, kRedDim, kGreen, kGreenDim, kAmber, kAmberDim,
    kCyan, kBlue, kViolet, kOrange, kColorCount
};

extern const uint32_t kPaletteRgb[kColorCount];

struct Font {
    const uint8_t* rows;
    int height;
    int advance;
};

const Font& smallFont();
const Font& largeFont();

class Canvas {
public:
    Canvas(int w, int h) : m_w(w), m_h(h), m_px((size_t)w * (size_t)h, kBlack) {}
    int width() const { return m_w; }
    int height() const { return m_h; }
    const uint8_t* pixels() const { return m_px.data(); }
    uint8_t at(int x, int y) const { return m_px[(size_t)y * (size_t)m_w + (size_t)x]; }

    void clear(uint8_t c);
    void fill(int x, int y, int w, int h, uint8_t c);
    void frame(int x, int y, int w, int h, uint8_t c);
    int text(int x, int y, const char* s, const Font& f, int scale, uint8_t c);
    static int textWidth(const char* s, const Font& f, int scale);

private:
    int m_w, m_h;
    std::vector<uint8_t> m_px;
};

}

#endif
