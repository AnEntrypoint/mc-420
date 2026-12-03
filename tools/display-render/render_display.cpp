#include "display/gui.h"
#include "display/status.h"
#include "display/text_layout.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using aloop::AudioThread;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    if (!ok) {
        std::fprintf(stderr, "display-render: FAIL: %s\n", what);
        g_failures++;
    }
}

struct Scenario {
    const char* name;
    AudioThread::Telemetry t;
    int64_t atMs;
};

AudioThread::Telemetry base() {
    AudioThread::Telemetry t{};
    t.audioSampleCount = 480000;
    t.poolChunks = 16384;
    t.poolFreeChunks = 15000;
    t.sustainGate = 1.0f;
    t.coreBusyPct[1] = 34.0f;
    return t;
}

std::vector<Scenario> scenarios() {
    std::vector<Scenario> v;
    {
        AudioThread::Telemetry t = base();
        v.push_back({"empty", t, 1000});
    }
    {
        AudioThread::Telemetry t = base();
        t.looperRec[0] = true;
        t.looperWriteIdx[0] = 48000.0f * 3.4f;
        t.inPeak = 0.3f;
        v.push_back({"first-take", t, 1000});
    }
    {
        AudioThread::Telemetry t = base();
        t.bpm = 121.4;
        t.linkPeers = 2;
        t.recordedBeats = 8.0f;
        t.masterPhaseBeats = 2.6f;
        t.fxBank = 2.0f;
        t.granulatorOn = true;
        t.inputRecordable[1] = 0.0f;
        t.inPeak = 0.12f;
        t.outPeak = 0.6f;
        for (int i = 0; i < 6; i++) {
            t.looperHasContent[i] = true;
            t.looperPlay[i] = i != 3;
            t.looperWrapLen[i] = 96000.0f;
            t.looperReadPos[i] = 96000.0f * (0.1f + 0.15f * (float)i);
            t.looperLevel[i] = 0.02f + 0.06f * (float)i;
        }
        t.looperRec[6] = true;
        t.looperWriteIdx[6] = 30000.0f;
        v.push_back({"performing", t, 1000});
    }
    {
        AudioThread::Telemetry t = base();
        t.bpm = 98.0;
        t.recordedBeats = 16.0f;
        t.masterPhaseBeats = 12.2f;
        t.sustainGate = 0.0f;
        t.synthEngaged = true;
        t.usbRecording = true;
        t.quantAllBeats = 1.0f;
        for (int i = 0; i < 20; i++) {
            t.looperHasContent[i] = true;
            t.looperPlay[i] = (i % 3) != 0;
            t.looperWrapLen[i] = 96000.0f;
            t.looperReadPos[i] = 48000.0f;
            t.looperLevel[i] = 0.1f;
        }
        t.xruns = 3;
        v.push_back({"xrun-alert", t, 1000});
    }
    return v;
}

aloop::DisplayStatus statusFor(const Scenario& sc) {
    aloop::StatusTracker tracker;
    AudioThread::Telemetry first = sc.t;
    first.xruns = 0;
    tracker.update(first, 48000, 0);
    first.audioSampleCount += 24000;
    tracker.update(first, 48000, sc.atMs / 2);
    AudioThread::Telemetry now = sc.t;
    now.audioSampleCount += 48000;
    return tracker.update(now, 48000, sc.atMs);
}

void writePpm(const std::string& path, const aloop::Canvas& c) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) { check(false, "cannot write ppm"); return; }
    std::fprintf(f, "P6\n%d %d\n255\n", c.width(), c.height());
    for (int y = 0; y < c.height(); y++)
        for (int x = 0; x < c.width(); x++) {
            const uint32_t rgb = aloop::kPaletteRgb[c.at(x, y)];
            const unsigned char px[3] = {(unsigned char)(rgb >> 16), (unsigned char)(rgb >> 8), (unsigned char)rgb};
            std::fwrite(px, 1, 3, f);
        }
    std::fclose(f);
}

std::string visible(const std::string& row) {
    std::string out;
    for (char ch : row) {
        const unsigned char u = (unsigned char)ch;
        if (u == aloop::kGlyphFull) out += '#';
        else if (u == aloop::kGlyphHollow) out += 'o';
        else if (u >= aloop::kGlyphBarBase && u < aloop::kGlyphFull) out += (char)('0' + (u - aloop::kGlyphBarBase + 1));
        else out += ch;
    }
    return out;
}

}

int main(int argc, char** argv) {
    const std::string outDir = argc > 1 ? argv[1] : ".";
    FILE* txt = std::fopen((outDir + "/text-layouts.txt").c_str(), "w");
    if (!txt) { std::fprintf(stderr, "display-render: cannot write %s\n", outDir.c_str()); return 2; }
    const int sizes[][2] = {{16, 2}, {20, 2}, {20, 4}, {40, 4}};
    for (const Scenario& sc : scenarios()) {
        const aloop::DisplayStatus s = statusFor(sc);
        aloop::Canvas gui(aloop::kGuiWidth, aloop::kGuiHeight);
        aloop::drawGui(s, gui);
        writePpm(outDir + "/gui-" + sc.name + ".ppm", gui);
        aloop::Canvas oled(128, 64);
        aloop::drawCompact(s, oled);
        writePpm(outDir + "/oled128x64-" + sc.name + ".ppm", oled);
        aloop::Canvas oled32(128, 32);
        aloop::drawCompact(s, oled32);
        writePpm(outDir + "/oled128x32-" + sc.name + ".ppm", oled32);
        for (const auto& sz : sizes) {
            const auto rows = aloop::layoutText(s, sz[0], sz[1]);
            check((int)rows.size() == sz[1], "row count");
            std::fprintf(txt, "%s %dx%d\n", sc.name, sz[0], sz[1]);
            for (const auto& r : rows) {
                check((int)r.size() == sz[0], "row width");
                for (char ch : r) check((unsigned char)ch < 0x7E, "character outside the shared HD44780/Crystalfontz range");
                std::fprintf(txt, "  |%s|\n", visible(r).c_str());
            }
        }
    }
    std::fclose(txt);

    aloop::DisplayStatus xr = statusFor(scenarios()[3]);
    check(xr.alertLevel == aloop::AlertLevel::Warn && std::strncmp(xr.alert, "XRUN", 4) == 0, "xrun raises a warning");
    check(xr.muted, "sustain gate 0 reads muted");
    aloop::StatusTracker stall;
    AudioThread::Telemetry t = base();
    stall.update(t, 48000, 0);
    check(stall.update(t, 48000, 500).alertLevel == aloop::AlertLevel::None, "no stall alert within 1 s");
    aloop::DisplayStatus stalled = stall.update(t, 48000, 1500);
    check(stalled.alertLevel == aloop::AlertLevel::Critical && std::strcmp(stalled.alert, "NO AUDIO") == 0, "stalled sample clock reads NO AUDIO");
    aloop::DisplayStatus perf = statusFor(scenarios()[2]);
    check(perf.transport == aloop::Transport::Recording && perf.recLooper == 6, "recording looper wins the transport word");
    check(perf.beat == 3 && perf.phraseBeats == 8, "beat 3 of 8");

    std::printf("display-render: %s\n", g_failures ? "FAIL" : "PASS");
    return g_failures ? 1 : 0;
}
