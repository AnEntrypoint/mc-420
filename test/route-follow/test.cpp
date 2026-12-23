#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>
#include <sys/stat.h>

#include "../../src/dsp/instrument_route.h"

struct Card { int index; const char* id; const char* name; bool capture; bool playback; bool usb; };

static void mk(const std::string& p) { mkdir(p.c_str(), 0755); }
static void put(const std::string& p, const std::string& text) {
    FILE* f = fopen(p.c_str(), "w");
    fputs(text.c_str(), f);
    fclose(f);
}

static void buildTree(const std::string& root, const std::vector<Card>& cards) {
    const std::string rm = "rm -rf " + root;
    if (system(rm.c_str()) != 0) exit(2);
    mk(root);
    std::string list;
    for (const Card& c : cards) {
        char line[256];
        snprintf(line, sizeof line, "%2d [%-15s]: %s\n                      %s\n", c.index, c.id, c.name, c.name);
        list += line;
        const std::string dir = root + "/card" + std::to_string(c.index);
        mk(dir);
        put(dir + "/id", std::string(c.id) + "\n");
        if (c.capture) { mk(dir + "/pcm0c"); put(dir + "/pcm0c/info", "x\n"); }
        if (c.playback) { mk(dir + "/pcm0p"); put(dir + "/pcm0p/info", "x\n"); }
        if (c.usb) put(dir + "/usbid", "0000:0000\n");
    }
    put(root + "/cards", list);
}

static Card headphones() { return Card{0, "Headphones", "bcm2835 Headphones", false, true, false}; }
static Card gadget() { return Card{1, "UAC2Gadget", "UAC2_Gadget", true, true, false}; }
static Card air(int index) { return Card{index, "AIR192", "M-Audio AIR 192|4", true, true, true}; }
static Card ko2(int index) { return Card{index, "KO2", "KO2 Audio Interface", true, true, true}; }

struct FakeDevice { std::string dev; std::string cardId; };

static std::string gProc;
static int gOpens = 0;
static int gCloses = 0;

static FakeDevice* openFake(const std::string& cardId) {
    if (!aloop::cardIdPresent(cardId, gProc)) return nullptr;
    gOpens++;
    FakeDevice* d = new FakeDevice;
    d->dev = "hw:" + cardId + ",0";
    d->cardId = cardId;
    return d;
}

static void closeFake(FakeDevice* d) {
    gCloses++;
    delete d;
}

static int failures = 0;
static void expect(const char* what, const std::string& got, const std::string& want) {
    bool ok = got == want;
    printf("%s %s: got %s want %s\n", ok ? "ok  " : "FAIL", what, got.c_str(), want.c_str());
    if (!ok) failures++;
}

static std::string desiredNow() {
    return aloop::desiredInstrumentCardId("", "AIR 192", "KO2", "hw:UAC2Gadget,0", gProc);
}

static std::string activeName(const aloop::InstrumentRoute<FakeDevice>& route) {
    const FakeDevice* a = route.active();
    return a ? a->cardId : std::string("none");
}

static std::string tick(aloop::InstrumentRoute<FakeDevice>& route) {
    aloop::followRoute(route, desiredNow(), openFake, closeFake, gProc);
    route.swapIfStaged();
    return activeName(route);
}

static bool bootTick(aloop::InstrumentRoute<FakeDevice>& route) {
    return aloop::adoptRoute(route, desiredNow(), openFake, closeFake, gProc);
}

static std::string readLog(FILE* log) {
    rewind(log);
    std::string out;
    char buf[512];
    while (fgets(buf, sizeof buf, log)) out += buf;
    return out;
}

int main() {
    char tmpl[] = "/tmp/route-follow-XXXXXX";
    std::string base = mkdtemp(tmpl);
    gProc = base + "/proc";

    buildTree(gProc, {headphones(), gadget()});
    aloop::InstrumentRoute<FakeDevice> boot(nullptr);
    bool up = false;
    for (int i = 0; i < 5; i++) up = bootTick(boot) || up;
    expect("no card at boot: the route stays empty over 5 retries", up ? "up" : activeName(boot), "none");
    expect("no card at boot: nothing opened", std::to_string(gOpens), "0");

    buildTree(gProc, {headphones(), gadget(), air(2)});
    up = bootTick(boot);
    expect("AIR 192 plugged after boot: audio opens without a restart", up ? activeName(boot) : "none", "AIR192");
    expect("AIR 192 plugged after boot: one open", std::to_string(gOpens), "1");

    buildTree(gProc, {headphones(), gadget(), air(2), ko2(3)});
    expect("after boot, KO2 plugged in with the AIR 192: AIR 192 stays", tick(boot), "AIR192");
    buildTree(gProc, {headphones(), gadget(), ko2(3)});
    expect("after boot, AIR 192 unplugged: KO2 takes over live", tick(boot), "KO2");
    expect("after boot: two opens in total", std::to_string(gOpens), "2");

    gOpens = 0;
    gCloses = 0;
    buildTree(gProc, {headphones(), gadget(), air(2)});
    aloop::InstrumentRoute<FakeDevice> route(openFake("AIR192"));
    expect("boot: the AIR 192 alone is the audio device", tick(route), "AIR192");
    expect("boot: one open", std::to_string(gOpens), "1");

    buildTree(gProc, {headphones(), gadget(), air(2), ko2(3)});
    expect("add KO2 while AIR 192 is live: KO2 is ignored, AIR 192 stays", tick(route), "AIR192");
    expect("add KO2 while AIR 192 is live: no reopen", std::to_string(gOpens), "1");

    buildTree(gProc, {headphones(), gadget(), ko2(2)});
    expect("remove AIR 192 with KO2 present: KO2 is the audio device", tick(route), "KO2");
    expect("remove AIR 192: one reopen", std::to_string(gOpens), "2");

    buildTree(gProc, {headphones(), gadget(), ko2(2), air(3)});
    expect("add AIR 192 back while KO2 is live: AIR 192 is the audio device", tick(route), "AIR192");
    expect("add AIR 192 back: one reopen", std::to_string(gOpens), "3");

    buildTree(gProc, {headphones(), gadget(), air(2)});
    expect("remove KO2 with AIR 192 live: AIR 192 stays, no reopen", tick(route), "AIR192");
    expect("remove KO2: opens unchanged", std::to_string(gOpens), "3");

    buildTree(gProc, {headphones(), gadget()});
    expect("remove AIR 192 with no interface left: the route holds its last device", tick(route), "AIR192");
    expect("no interface: no reopen attempted", std::to_string(gOpens), "3");

    buildTree(gProc, {headphones(), gadget(), ko2(2)});
    expect("add KO2 alone: KO2 is the audio device", tick(route), "KO2");
    expect("add KO2 alone: one reopen", std::to_string(gOpens), "4");

    buildTree(gProc, {headphones(), gadget(), ko2(2), air(3)});
    expect("add AIR 192 while KO2 is live: AIR 192 is the audio device", tick(route), "AIR192");
    expect("add AIR 192 while KO2 is live: one reopen", std::to_string(gOpens), "5");

    route.markFailed();
    expect("AIR 192 still present but its handle failed: the same card is reopened", tick(route), "AIR192");
    expect("failed handle: one reopen", std::to_string(gOpens), "6");
    tick(route);
    expect("the retired handle is closed on the next tick", std::to_string(gCloses), "5");

    aloop::StandbyRetry retry;
    expect("nothing refused yet: any card may be tried", retry.mayTry("EP40", 0) ? "yes" : "no", "yes");
    retry.refused("EP40", 1000000);
    expect("a refused stand-in waits", retry.mayTry("EP40", 3000000) ? "yes" : "no", "no");
    expect("the pulled card that is back does not wait for the refused stand-in", retry.mayTry("AIR192", 3000000) ? "yes" : "no", "yes");
    expect("a refused stand-in is tried again after ten seconds", retry.mayTry("EP40", 11000000) ? "yes" : "no", "yes");

    const int kDecisions = 2000;
    auto d0 = std::chrono::steady_clock::now();
    for (int i = 0; i < kDecisions; i++) tick(route);
    auto d1 = std::chrono::steady_clock::now();
    const double usPerTick = std::chrono::duration<double, std::micro>(d1 - d0).count() / kDecisions;
    expect("steady state never reopens", std::to_string(gOpens), "6");

    const long kSwapChecks = 20000000;
    long swaps = 0;
    auto s0 = std::chrono::steady_clock::now();
    for (long i = 0; i < kSwapChecks; i++) if (route.swapIfStaged()) swaps++;
    auto s1 = std::chrono::steady_clock::now();
    const double nsPerCheck = std::chrono::duration<double, std::nano>(s1 - s0).count() / kSwapChecks;
    expect("audio-side block check performs no swap when nothing is staged", std::to_string(swaps), "0");

    FILE* log = tmpfile();
    std::string instrument = "hw:2,0";
    bool rejected = aloop::rejectCardIndexConfig(instrument, "instrument_device", "", "chosen by the match and the KO2 rule", log);
    expect("instrument_device=hw:2,0 is rejected at load", rejected ? "rejected" : "kept", "rejected");
    expect("the rejected instrument_device falls back to auto selection", instrument, "");
    expect("the rejection is logged with its key and value",
           readLog(log).find("instrument_device=hw:2,0 names a card by index") != std::string::npos ? "logged" : "silent", "logged");

    std::string plug = "plughw:1";
    expect("instrument_device=plughw:1 (index form) is rejected too",
           aloop::rejectCardIndexConfig(plug, "instrument_device", "", "auto", log) ? "rejected" : "kept", "rejected");

    std::string named = "hw:AIR192,0";
    expect("instrument_device=hw:AIR192,0 (card id) is kept",
           aloop::rejectCardIndexConfig(named, "instrument_device", "", "auto", log) ? "rejected" : named, "hw:AIR192,0");

    std::string audio = "hw:1,0";
    aloop::rejectCardIndexConfig(audio, "audio_device", "hw:UAC2Gadget,0", "gadget stays named", log);
    expect("audio_device=hw:1,0 falls back to the named gadget", audio, "hw:UAC2Gadget,0");

    buildTree(gProc, {headphones(), gadget(), air(2)});
    expect("with the numeric value removed, the instrument follows the AIR 192 by its id",
           aloop::desiredInstrumentCardId(instrument, "AIR 192", "KO2", "hw:UAC2Gadget,0", gProc), "AIR192");
    expect("with the gadget excluded by its named id, the AIR 192 is the only candidate",
           aloop::desiredInstrumentCardId("", "", "", audio, gProc), "AIR192");
    fclose(log);

    printf("measured (host): monitor tick with no switch %.1f us (reads /proc/asound); audio-side swap check %.2f ns per block\n", usPerTick, nsPerCheck);
    printf("not measured on host: the ALSA open and configure cost, which needs the board's USB devices\n");

    route.reap();
    boot.reap();
    std::string cmd = "rm -rf " + base;
    if (system(cmd.c_str()) != 0) return 2;
    printf(failures ? "route-follow: FAIL\n" : "route-follow: PASS\n");
    return failures ? 1 : 0;
}
