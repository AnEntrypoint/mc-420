#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <memory>
#include <vector>
#include "faust_min.h"
#include "loop_pre.cpp"
#include "guitar_lofi.cpp"

static const char* kPreNames[] = {
    "defaults", "LPCUT=0 (closed LP)", "LPCUT=0.5", "HPCUT=1", "LPRES=1",
    "ENGAGED=1 (pitch engaged)", "fx/keys/multimode=1", "DIV=4 MLB=16 (microrepeat)", "fx/extfreqdet=220"
};
static const char* kChainNames[] = {
    "defaults", "fx2/GATEAMT=1 GATEPHASE=0.125", "fx2/DISTAMT=1", "fx2/BITCRUSHAMT=1", "fx2/FLANGEAMT=1",
    "fx2/VINYLAMT=1", "fx2/FLUTTERAMT=1", "fx2/TREMOLOAMT=1", "fx2/PHASERAMT=1"
};

static void setZone(ZoneUI& ui, const char* k, float v) {
    if (!ui.set(k, v)) { std::printf("MISSING zone %s\n", k); std::exit(3); }
}

static void applyPre(int i, ZoneUI& ui) {
    switch (i) {
    case 1: setZone(ui, "LPCUT", 0.0f); break;
    case 2: setZone(ui, "LPCUT", 0.5f); break;
    case 3: setZone(ui, "HPCUT", 1.0f); break;
    case 4: setZone(ui, "LPRES", 1.0f); break;
    case 5: setZone(ui, "ENGAGED", 1.0f); break;
    case 6: setZone(ui, "fx/keys/multimode", 1.0f); break;
    case 7: setZone(ui, "DIV", 4.0f); setZone(ui, "MLB", 16.0f); break;
    case 8: setZone(ui, "fx/extfreqdet", 220.0f); break;
    default: break;
    }
}

static void applyFx(int i, ZoneUI& ui) {
    switch (i) {
    case 1: setZone(ui, "fx2/GATEAMT", 1.0f); setZone(ui, "fx2/GATEPHASE", 0.125f); break;
    case 2: setZone(ui, "fx2/DISTAMT", 1.0f); break;
    case 3: setZone(ui, "fx2/BITCRUSHAMT", 1.0f); break;
    case 4: setZone(ui, "fx2/FLANGEAMT", 1.0f); break;
    case 5: setZone(ui, "fx2/VINYLAMT", 1.0f); break;
    case 6: setZone(ui, "fx2/FLUTTERAMT", 1.0f); break;
    case 7: setZone(ui, "fx2/TREMOLOAMT", 1.0f); break;
    case 8: setZone(ui, "fx2/PHASERAMT", 1.0f); break;
    default: break;
    }
}

static float peakOf(const float* x, int n) {
    float m = 0.0f;
    for (int i = 0; i < n; i++) { float a = std::fabs(x[i]); if (a > m) m = a; }
    return m;
}

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const bool chain = std::strcmp(argv[1], "chain") == 0;
    const int idx = std::atoi(argv[2]);
    const int N = 64;
    const int blocks = 96000 / N;
    const int warm = 24000 / N;
    const float PI_F = 3.14159265358979f;

    std::unique_ptr<AloopPreDsp> pre(new AloopPreDsp());
    pre->init(48000);
    ZoneUI up;
    pre->buildUserInterface(&up);
    std::unique_ptr<GuitarLofiFxDsp> fx(new GuitarLofiFxDsp());
    fx->init(48000);
    ZoneUI ux;
    fx->buildUserInterface(&ux);
    if (chain) applyFx(idx, ux); else applyPre(idx, up);

    std::vector<float> dry(N, 0.0f), zero(N, 0.0f), homeOut(N, 0.0f);
    std::vector<float> o0(N), o1(N), o2(N), o3(N);
    float* ins[15];
    for (int k = 0; k < 15; k++) ins[k] = zero.data();
    float* outs[4] = { o0.data(), o1.data(), o2.data(), o3.data() };
    float* fxIn[1] = { dry.data() };
    float* fxOut[1] = { homeOut.data() };

    float pIn = 0.0f, pHome = 0.0f, pPre = 0.0f, pMaster = 0.0f;
    long t = 0;
    for (int b = 0; b < blocks; b++) {
        for (int i = 0; i < N; i++, t++) dry[i] = 0.04f * std::sin(2.0f * PI_F * 220.0f * (float)t / 48000.0f);
        if (chain) {
            fx->compute(N, fxIn, fxOut);
            ins[0] = homeOut.data();
        } else {
            ins[0] = dry.data();
        }
        pre->compute(N, ins, outs);
        if (b >= warm) {
            pIn = std::fmax(pIn, peakOf(dry.data(), N));
            pHome = std::fmax(pHome, peakOf(homeOut.data(), N));
            pPre = std::fmax(pPre, peakOf(o0.data(), N));
            pMaster = std::fmax(pMaster, peakOf(o2.data(), N));
        }
    }
    const char* name = chain ? kChainNames[idx] : kPreNames[idx];
    if (chain) {
        std::printf("chain %-32s in=%.5f homeFx=%.5f preFilterOut=%.5f masterIn=%.5f\n", name, pIn, pHome, pPre, pMaster);
    } else {
        std::printf("pre   %-32s in=%.5f preFilterOut=%.5f masterIn=%.5f\n", name, pIn, pPre, pMaster);
    }
    return 0;
}
