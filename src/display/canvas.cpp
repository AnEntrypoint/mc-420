#include "canvas.h"
#include "font_data.h"

#include <cstring>

namespace aloop {

const uint32_t kPaletteRgb[kColorCount] = {
    0x000000, 0x15171c, 0x2a2e36, 0x6b7280, 0xe5e7eb, 0xffffff,
    0xef4444, 0x5b1a1a, 0x22c55e, 0x14532d, 0xf59e0b, 0x5c3d0a,
    0x22d3ee, 0x3b82f6, 0xa855f7, 0xf97316,
};

const Font& smallFont() {
    static const Font f{&kFont5x7[0][0], 7, 6};
    return f;
}

const Font& largeFont() {
    static const Font f{&kFont6x13[0][0], 13, 7};
    return f;
}

void Canvas::clear(uint8_t c) { std::memset(m_px.data(), c, m_px.size()); }

void Canvas::fill(int x, int y, int w, int h, uint8_t c) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > m_w ? m_w : x + w, y1 = y + h > m_h ? m_h : y + h;
    if (x1 <= x0) return;
    for (int yy = y0; yy < y1; yy++) std::memset(&m_px[(size_t)yy * (size_t)m_w + (size_t)x0], c, (size_t)(x1 - x0));
}

void Canvas::frame(int x, int y, int w, int h, uint8_t c) {
    fill(x, y, w, 1, c);
    fill(x, y + h - 1, w, 1, c);
    fill(x, y, 1, h, c);
    fill(x + w - 1, y, 1, h, c);
}

int Canvas::text(int x, int y, const char* s, const Font& f, int scale, uint8_t c) {
    int cx = x;
    for (; *s; s++) {
        unsigned ch = (unsigned char)*s;
        if (ch < 32 || ch > 126) ch = '?';
        const uint8_t* g = f.rows + (size_t)(ch - 32) * (size_t)f.height;
        if (scale == 1 && cx >= 0 && y >= 0 && cx + 8 <= m_w && y + f.height <= m_h) {
            uint8_t* dst = &m_px[(size_t)y * (size_t)m_w + (size_t)cx];
            for (int r = 0; r < f.height; r++, dst += m_w)
                for (unsigned bits = g[r], b = 0; bits; bits = (bits << 1) & 0xFF, b++)
                    if (bits & 0x80) dst[b] = c;
            cx += f.advance;
            continue;
        }
        for (int r = 0; r < f.height; r++) {
            const uint8_t bits = g[r];
            if (!bits) continue;
            for (int b = 0; b < 8; b++)
                if (bits & (0x80 >> b)) fill(cx + b * scale, y + r * scale, scale, scale, c);
        }
        cx += f.advance * scale;
    }
    return cx - x;
}

int Canvas::textWidth(const char* s, const Font& f, int scale) {
    return (int)std::strlen(s) * f.advance * scale;
}

}
