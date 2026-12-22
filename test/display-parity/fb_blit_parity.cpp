#include "display/fb_blit.h"
#include "display/gui.h"
#include "display/status.h"

#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

using namespace aloop;

struct TileReference {
    uint8_t* base = nullptr;
    size_t stride = 0;
    int bytes = 4, scale = 1, ox = 0, oy = 0;
    uint32_t px[kColorCount] = {};
    std::vector<uint8_t> prev, row;
    static constexpr int kTileW = 16, kTileH = 12;
    void configure(uint8_t* b, size_t s, int by, int sc, int x, int y, const uint32_t* p) {
        base = b; stride = s; bytes = by; scale = sc; ox = x; oy = y;
        for (int i = 0; i < kColorCount; i++) px[i] = p[i];
        prev.assign((size_t)kGuiWidth * kGuiHeight, 0xFF);
        row.assign((size_t)kTileW * (size_t)scale * 4, 0);
    }
    size_t show(const Canvas& c) {
        size_t written = 0;
        for (int ty = 0; ty < kGuiHeight; ty += kTileH)
            for (int tx = 0; tx < kGuiWidth; tx += kTileW) {
                bool dirty = false;
                for (int y = ty; y < ty + kTileH && !dirty; y++)
                    dirty = memcmp(c.pixels() + (size_t)y * kGuiWidth + tx, &prev[(size_t)y * kGuiWidth + tx], kTileW) != 0;
                if (!dirty) continue;
                for (int y = ty; y < ty + kTileH; y++) {
                    const uint8_t* src = c.pixels() + (size_t)y * kGuiWidth + tx;
                    memcpy(&prev[(size_t)y * kGuiWidth + tx], src, kTileW);
                    uint8_t* r = row.data();
                    size_t o = 0;
                    for (int x = 0; x < kTileW; x++) {
                        const uint32_t p = px[src[x]];
                        for (int k = 0; k < scale; k++) {
                            if (bytes == 4) memcpy(&r[o], &p, 4);
                            else { const uint16_t p16 = (uint16_t)p; memcpy(&r[o], &p16, 2); }
                            o += (size_t)bytes;
                        }
                    }
                    for (int k = 0; k < scale; k++) {
                        uint8_t* dst = base + (size_t)(oy + y * scale + k) * stride + (size_t)(ox + tx * scale) * (size_t)bytes;
                        memcpy(dst, r, o);
                        written += o;
                    }
                }
            }
        return written;
    }
};

int main() {
    int failures = 0;
    std::mt19937 rng(12345);
    const int scales[] = {1, 2, 3, 6};
    const int byteCounts[] = {2, 4};
    for (int bytes : byteCounts)
        for (int scale : scales) {
            const int ox = 7, oy = 5;
            const size_t stride = (size_t)(kGuiWidth * scale + 2 * ox + 13) * (size_t)bytes;
            const size_t rows = (size_t)(kGuiHeight * scale + 2 * oy);
            std::vector<uint8_t> fbRef(stride * rows, 0), fbNew(stride * rows, 0);
            uint32_t pal[kColorCount];
            for (int i = 0; i < kColorCount; i++) pal[i] = bytes == 4 ? 0x01000000u * (uint32_t)i + 0x00102030u * (uint32_t)(i + 1) : (uint32_t)(0x0841u * (uint32_t)(i + 3));
            TileReference ref;
            ref.configure(fbRef.data(), stride, bytes, scale, ox, oy, pal);
            ScaledBlit blit;
            blit.configure(fbNew.data() + (size_t)oy * stride + (size_t)ox * (size_t)bytes, stride, bytes, scale, kGuiWidth, kGuiHeight, pal);
            Canvas c(kGuiWidth, kGuiHeight);
            DisplayStatus s;
            s.transport = Transport::Playing;
            s.phraseBeats = 16;
            s.bpm = 120.0;
            s.loopsWithContent = 4;
            for (int i = 0; i < 4; i++) s.loopers[i].state = LooperState::Playing;
            size_t refBytes = 0, newBytes = 0;
            const int frames = 400;
            for (int f = 0; f < frames; f++) {
                const float t = (float)f / (float)frames;
                s.phrase01 = t;
                s.beat = (int)(t * 16.0f) % 16 + 1;
                for (int i = 0; i < 4; i++) {
                    s.loopers[i].progress = std::fmod(t * (float)(i + 1), 1.0f);
                    s.loopers[i].level = std::uniform_real_distribution<float>(0.0f, 0.4f)(rng);
                }
                s.inLevel = std::uniform_real_distribution<float>(0.0f, 0.6f)(rng);
                s.outLevel = std::uniform_real_distribution<float>(0.0f, 0.6f)(rng);
                s.cpuPct = 30.0f + (float)(f % 7);
                s.blink = (f / 2) % 2 == 0;
                drawGui(s, c);
                if (f % 50 == 49) {
                    for (int k = 0; k < 20; k++) {
                        const int x = (int)(rng() % kGuiWidth), y = (int)(rng() % kGuiHeight);
                        c.fill(x, y, 1 + (int)(rng() % 40), 1 + (int)(rng() % 3), (uint8_t)(rng() % kColorCount));
                    }
                }
                const size_t rb = ref.show(c);
                const size_t nb = blit.show(c);
                if (f > 0) { refBytes += rb; newBytes += nb; }
                if (fbRef != fbNew) {
                    printf("MISMATCH bytes=%d scale=%d frame=%d\n", bytes, scale, f);
                    failures++;
                    break;
                }
            }
            printf("bytes=%d scale=%d frames=%d identical=%s tile-path=%zu row-span-path=%zu ratio=%.2f\n", bytes, scale, frames,
                   fbRef == fbNew ? "yes" : "no", refBytes, newBytes, newBytes ? (double)refBytes / (double)newBytes : 0.0);
        }
    printf(failures ? "FAIL\n" : "PASS\n");
    return failures ? 1 : 0;
}
