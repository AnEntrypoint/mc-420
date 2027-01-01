#include "portal/portal_surface.h"

#include <chrono>
#include <cstddef>
#include <cstdio>
#include <memory>
#include <thread>

using namespace aloop;

namespace {

struct Msg { uint8_t type, channel, d1, d2; };

int failures = 0;

void check(const char* name, bool good) {
    printf("%s%s\n", good ? "ok   " : "FAIL ", name);
    if (!good) failures++;
}

struct Place { const char* name; size_t at, size, writtenAt, writtenSize; };
#define IN_FRAME(field, at, size) Place{ #field, offsetof(PortalFrame, field), sizeof(PortalFrame::field), at, size }
#define IN_LOOPER(field, at, size) Place{ "looper." #field, offsetof(PortalLooper, field), sizeof(PortalLooper::field), at, size }
constexpr int kWrittenForVersion = 5;
constexpr size_t kWrittenFrameSize = 922;
constexpr Place kPlaces[] = {
    IN_FRAME(magic, 0, 4),
    IN_FRAME(version, 4, 2),
    IN_FRAME(size, 6, 2),
    IN_FRAME(nowUs, 8, 8),
    IN_FRAME(anchorUs, 16, 8),
    IN_FRAME(anchorBeat, 24, 8),
    IN_FRAME(bpm, 32, 8),
    IN_FRAME(phraseStartBeat, 40, 8),
    IN_FRAME(phraseBeats, 48, 4),
    IN_FRAME(outputLatencyUs, 52, 4),
    IN_FRAME(flags, 56, 4),
    IN_FRAME(xruns, 60, 4),
    IN_FRAME(skippedFrames, 64, 4),
    IN_FRAME(poolExhausted, 68, 4),
    IN_FRAME(roundTripSamples, 72, 2),
    IN_FRAME(sampleRateDiv100, 74, 2),
    IN_FRAME(coreBusy, 76, 4),
    IN_FRAME(inPeak, 80, 1),
    IN_FRAME(outPeak, 81, 1),
    IN_FRAME(masterPeak, 82, 1),
    IN_FRAME(poolFree, 83, 1),
    IN_FRAME(linkPeers, 84, 1),
    IN_FRAME(saveState, 85, 1),
    IN_FRAME(savePercent, 86, 1),
    IN_FRAME(playMode, 87, 1),
    IN_FRAME(shuffleMode, 88, 1),
    IN_FRAME(gateMode, 89, 1),
    IN_FRAME(fxBank, 90, 1),
    IN_FRAME(dialPage, 91, 1),
    IN_FRAME(synthVoices, 92, 1),
    IN_FRAME(synthLoad, 93, 1),
    IN_FRAME(controllers, 94, 1),
    IN_FRAME(approval, 95, 1),
    IN_FRAME(approvalSerial, 96, 1),
    IN_FRAME(bleRadio, 97, 1),
    IN_FRAME(blePairing, 98, 1),
    IN_FRAME(bleLinks, 99, 1),
    IN_FRAME(patternNotes, 100, 1),
    IN_FRAME(dialsWithAMove, 101, 1),
    IN_FRAME(surface, 102, 1),
    IN_FRAME(surfacePage, 103, 1),
    IN_FRAME(dial, 104, 16),
    IN_FRAME(looper, 120, 160),
    IN_FRAME(led, 280, 128),
    IN_FRAME(bleName, 408, 32),
    IN_FRAME(inputDial, 440, 4),
    IN_FRAME(inputPeak, 444, 2),
    IN_FRAME(keyScale, 446, 20),
    IN_FRAME(keyChord, 466, 16),
    IN_FRAME(heldPads, 482, 16),
    IN_FRAME(heldKeys, 498, 16),
    IN_FRAME(held, 514, 1),
    IN_FRAME(heldDials, 515, 1),
    IN_FRAME(dialRest, 516, 16),
    IN_FRAME(turnedDial, 532, 1),
    IN_FRAME(handTurns, 533, 1),
    IN_FRAME(holdStays, 534, 1),
    IN_FRAME(shelfFamily, 535, 1),
    IN_FRAME(heldTargets, 536, 4),
    IN_FRAME(move, 540, 256),
    IN_FRAME(shelfPlaces, 796, 2),
    IN_FRAME(chosenSound, 798, 1),
    IN_FRAME(chosenKit, 799, 1),
    IN_FRAME(synthSound, 800, 11),
    IN_FRAME(synthFamily, 811, 11),
    IN_FRAME(synthDial, 822, 88),
    IN_FRAME(chosenPlace, 910, 2),
    IN_FRAME(soundShape, 912, 1),
    IN_FRAME(buildBarsX8, 913, 1),
    IN_FRAME(loopsToTurn, 914, 4),
    IN_FRAME(arrangementToCome, 918, 1),
    IN_FRAME(coming, 919, 1),
    IN_FRAME(sweetFrom, 920, 1),
    IN_FRAME(sweetTo, 921, 1),
    IN_LOOPER(level, 0, 1),
    IN_LOOPER(volume, 1, 1),
    IN_LOOPER(state, 2, 1),
    IN_LOOPER(reserved, 3, 1),
    IN_LOOPER(beatsX64, 4, 2),
    IN_LOOPER(phaseStartX64, 6, 2),
};

bool stands(const Place& p) {
    if (p.at == p.writtenAt && p.size == p.writtenSize) return true;
    printf("     %s is %zu bytes at %zu, written down as %zu at %zu\n", p.name, p.size, p.at, p.writtenSize, p.writtenAt);
    return false;
}

bool everyPlaceStands() {
    bool all = true;
    for (const Place& p : kPlaces) all = stands(p) && all;
    return all;
}

struct Controller {
    PortalSurface& surface;
    int source;
    const char* name;
    Msg out[4] = {};
    int send(uint8_t type, uint8_t channel, uint8_t number, uint8_t value) {
        out[0] = Msg{};
        return surface.mapInput(source, name, Msg{ type, channel, number, value }, out, [] { return -7; });
    }
    bool gives(uint8_t type, uint8_t channel, uint8_t number) const { return out[0].type == type && out[0].channel == channel && out[0].d1 == number; }
};

}

int main(int argc, char** argv) {
    if (argc != 2) { fprintf(stderr, "usage: surface <map file to write>\n"); return 2; }
    FILE* f = fopen(argv[1], "w");
    if (!f) { perror(argv[1]); return 2; }
    fputs("KEYS|note 0 36 note 0 2 direct\nKEYS|note 9 36 note 0 3 direct\nKEYS|note 0 40 cc 2 64 direct\nKEYS|note 0 41 note 0 1 ignore\n", f);
    fclose(f);
    check("the places of the frame are written down for the version it has", kPortalVersion == kWrittenForVersion);
    check("every field of that version stands where the page and the bench read it, and the frame has grown at its end only", everyPlaceStands() && sizeof(PortalFrame) >= kWrittenFrameSize && sizeof(PortalLooper) == 8);
    Place moved = kPlaces[0];
    moved.at++;
    check("a field that has moved is seen", !stands(moved));

    const auto surface = std::make_unique<PortalSurface>();
    surface->reloadMap(argv[1]);
    Controller keys{ *surface, 3, "KEYS" };

    check("a learned key presses its action", keys.send(0x90, 0, 36, 100) == 1 && keys.gives(0x90, 0, 2));
    check("a learned pad on the same note presses its own", keys.send(0x90, 9, 36, 100) == 1 && keys.gives(0x90, 0, 3));
    check("the key lets go of its action while the pad is held", keys.send(0x80, 0, 36, 0) == 1 && keys.gives(0x80, 0, 2));
    check("the pad lets go of its own", keys.send(0x90, 9, 36, 0) == 1 && keys.gives(0x80, 0, 3));
    check("a note learned as a control change lets go on its channel", keys.send(0x90, 0, 40, 90) == 1 && keys.gives(0xB0, 2, 64) && keys.send(0x80, 0, 40, 0) == 1 && keys.gives(0xB0, 2, 64) && keys.out[0].d2 == 0);
    check("an ignored key says nothing either way", keys.send(0x90, 0, 41, 90) == 0 && keys.send(0x80, 0, 41, 0) == 0);

    keys.send(0x90, 0, 36, 100);
    Controller other{ *surface, 3, "OTHER" };
    check("a controller that takes over the source plays its own key", other.send(0x90, 0, 36, 100) == -7);
    check("and its release is its own", other.send(0x80, 0, 36, 0) == -7);

    PortalSurface& counted = *surface;
    counted.watch(false);
    const bool early = counted.controllersCounted();
    counted.publishPage(PortalDialPage::Dub, 0, 1);
    counted.watch(false);
    check("a count of controllers holds from its publishing while the page is watched", !early && counted.controllersCounted() && counted.controllers() == 1);
    std::this_thread::sleep_for(std::chrono::microseconds(PortalSurface::kWatchLapseUs + 100000));
    counted.watch(false);
    check("after nobody has looked for a while the old count does not stand for a new one", !counted.controllersCounted());

    printf(failures ? "%d checks failed\n" : "the learned map lets go of what it pressed\n", failures);
    return failures ? 1 : 0;
}
