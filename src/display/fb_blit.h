#ifndef ALOOP_DISPLAY_FB_BLIT_H
#define ALOOP_DISPLAY_FB_BLIT_H

#include "canvas.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace aloop {

class ScaledBlit {
public:
    static constexpr int kMergeGapPixels = 8;

    void configure(uint8_t* origin, size_t stride, int bytesPerPixel, int scale, int canvasW, int canvasH,
                   const uint32_t* pixelOfColor) {
        m_origin = origin;
        m_stride = stride;
        m_bytes = bytesPerPixel;
        m_scale = scale;
        m_w = canvasW;
        m_h = canvasH;
        for (int i = 0; i < kColorCount; i++) m_px[i] = pixelOfColor[i];
        m_prev.assign((size_t)canvasW * (size_t)canvasH, kNeverDrawn);
        m_row.assign((size_t)canvasW * (size_t)scale * (size_t)bytesPerPixel, 0);
    }

    size_t show(const Canvas& c) {
        size_t written = 0;
        for (int y = 0; y < m_h; y++) {
            const uint8_t* src = c.pixels() + (size_t)y * (size_t)m_w;
            uint8_t* prev = &m_prev[(size_t)y * (size_t)m_w];
            if (std::memcmp(src, prev, (size_t)m_w) == 0) continue;
            int x = 0;
            while (x < m_w) {
                while (x < m_w && src[x] == prev[x]) x++;
                if (x == m_w) break;
                int end = x + 1;
                for (int k = end; k < m_w && k - end < kMergeGapPixels; k++)
                    if (src[k] != prev[k]) end = k + 1;
                written += writeSpan(y, x, end, src);
                std::memcpy(prev + x, src + x, (size_t)(end - x));
                x = end;
            }
        }
        return written;
    }

private:
    static constexpr uint8_t kNeverDrawn = 0xFF;

    size_t writeSpan(int y, int x0, int x1, const uint8_t* src) {
        uint8_t* row = m_row.data();
        size_t o = 0;
        for (int x = x0; x < x1; x++) {
            const uint32_t px = m_px[src[x]];
            for (int k = 0; k < m_scale; k++) {
                if (m_bytes == 4) std::memcpy(&row[o], &px, 4);
                else { const uint16_t p16 = (uint16_t)px; std::memcpy(&row[o], &p16, 2); }
                o += (size_t)m_bytes;
            }
        }
        uint8_t* dst = m_origin + (size_t)y * (size_t)m_scale * m_stride + (size_t)x0 * (size_t)m_scale * (size_t)m_bytes;
        for (int k = 0; k < m_scale; k++, dst += m_stride) std::memcpy(dst, row, o);
        return o * (size_t)m_scale;
    }

    uint8_t* m_origin = nullptr;
    size_t m_stride = 0;
    int m_bytes = 4, m_scale = 1, m_w = 0, m_h = 0;
    uint32_t m_px[kColorCount] = {};
    std::vector<uint8_t> m_prev;
    std::vector<uint8_t> m_row;
};

}

#endif
