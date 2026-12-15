#include <cstdio>
#include <cstdlib>
#include <string>
#include <sys/stat.h>

#include "../../src/control/input_routing.h"

static void mk(const std::string& p) { mkdir(p.c_str(), 0755); }
static void put(const std::string& p, const std::string& text) {
    FILE* f = fopen(p.c_str(), "w");
    fputs(text.c_str(), f);
    fclose(f);
}

static const char kCardsWithKo2[] =
    " 1 [AIR192         ]: USB-Audio - M-Audio AIR 192|4\n"
    "                      M-Audio AIR 192|4\n"
    " 2 [KO2            ]: USB-Audio - KO2 Audio Interface\n"
    "                      KO2 Audio Interface\n";
static const char kCardsWithoutKo2[] =
    " 1 [AIR192         ]: USB-Audio - M-Audio AIR 192|4\n"
    "                      M-Audio AIR 192|4\n";

static std::string makeProc(const std::string& root, const char* cards) {
    mk(root);
    put(root + "/cards", cards);
    return root;
}

static int failures = 0;
static void expect(const char* what, const std::string& got, const std::string& want) {
    bool ok = got == want;
    printf("%s %s: got %s want %s\n", ok ? "ok  " : "FAIL", what, got.c_str(), want.c_str());
    if (!ok) failures++;
}

static std::string bits(const bool* v, int n) {
    std::string s;
    for (int i = 0; i < n; i++) s += v[i] ? '1' : '0';
    return s;
}

int main() {
    char tmpl[] = "/tmp/input-routing-XXXXXX";
    std::string base = mkdtemp(tmpl);
    const std::string withKo2 = makeProc(base + "/ko2", kCardsWithKo2);
    const std::string withoutKo2 = makeProc(base + "/air", kCardsWithoutKo2);
    const std::string modes = base + "/input_modes";
    const bool processed[2] = { true, true };
    const bool passthrough[2] = { false, false };
    bool out[2] = { false, false };

    put(modes, "00\n");
    aloop::loadInputModes(out, 2, processed, "KO2", modes.c_str(), withoutKo2);
    expect("no KO2 keeps the stored passthrough modes", bits(out, 2), "00");

    aloop::loadInputModes(out, 2, processed, "KO2", modes.c_str(), withKo2);
    expect("a present KO2 forces both inputs processed-looped over stored passthrough", bits(out, 2), "11");
    aloop::loadInputModes(out, 2, processed, "KO2", modes.c_str(), withKo2);
    expect("the forced modes hold on a second load, as after a service restart", bits(out, 2), "11");

    put(modes, "10\n");
    aloop::loadInputModes(out, 2, processed, "KO2", modes.c_str(), withoutKo2);
    expect("no KO2 keeps a stored mixed mode", bits(out, 2), "10");
    aloop::loadInputModes(out, 2, passthrough, "", modes.c_str(), withKo2);
    expect("an empty KO2 match never forces", bits(out, 2), "10");
    aloop::loadInputModes(out, 2, passthrough, "KO3", modes.c_str(), withKo2);
    expect("a configured KO2 that is not attached does not force", bits(out, 2), "10");

    aloop::loadInputModes(out, 2, passthrough, "KO2", (base + "/missing").c_str(), withKo2);
    expect("a present KO2 forces even with no stored file", bits(out, 2), "11");
    aloop::loadInputModes(out, 2, passthrough, "KO2", (base + "/missing").c_str(), withoutKo2);
    expect("no KO2 and no stored file keeps the boot defaults", bits(out, 2), "00");

    const bool t1[1] = { aloop::toggledInputRecordable(true, true) };
    expect("a pad press on a forced input stays processed-looped", bits(t1, 1), "1");
    const bool t2[1] = { aloop::toggledInputRecordable(false, true) };
    expect("a pad press on a forced passthrough input restores processed-looped", bits(t2, 1), "1");
    const bool t3[1] = { aloop::toggledInputRecordable(true, false) };
    expect("an unforced pad press sends processed-looped to passthrough", bits(t3, 1), "0");
    const bool t4[1] = { aloop::toggledInputRecordable(false, false) };
    expect("an unforced pad press sends passthrough back to processed-looped", bits(t4, 1), "1");

    std::string cmd = "rm -rf " + base;
    if (system(cmd.c_str()) != 0) return 2;
    printf(failures ? "input-routing: FAIL\n" : "input-routing: PASS\n");
    return failures ? 1 : 0;
}
