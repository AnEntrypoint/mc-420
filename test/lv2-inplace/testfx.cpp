#include <lv2/core/lv2.h>
#include <cmath>
#include <cstdlib>

struct TestFx { const float* in = nullptr; float* out = nullptr; const float* gain = nullptr; float y = 0.0f; };

static LV2_Handle instantiate(const LV2_Descriptor*, double, const char*, const LV2_Feature* const*) { return new TestFx; }
static void connect(LV2_Handle h, uint32_t port, void* data) {
    TestFx* f = (TestFx*)h;
    if (port == 0) f->in = (const float*)data;
    else if (port == 1) f->out = (float*)data;
    else if (port == 2) f->gain = (const float*)data;
}
static void run(LV2_Handle h, uint32_t n) {
    TestFx* f = (TestFx*)h;
    const float g = *f->gain;
    for (uint32_t i = 0; i < n; i++) {
        const float x = f->in[i];
        f->y = 0.9f * f->y + 0.1f * std::tanh(g * x);
        f->out[i] = f->y + 0.5f * x;
    }
}
static void cleanup(LV2_Handle h) { delete (TestFx*)h; }
static const LV2_Descriptor kDesc = {"urn:mc420:testfx", instantiate, connect, nullptr, run, nullptr, cleanup, nullptr};
extern "C" LV2_SYMBOL_EXPORT const LV2_Descriptor* lv2_descriptor(uint32_t i) { return i == 0 ? &kDesc : nullptr; }
