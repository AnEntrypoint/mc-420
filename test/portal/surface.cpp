#include "portal/portal_surface.h"

#include <cstdio>
#include <memory>

using namespace aloop;

namespace {

struct Msg { uint8_t type, channel, d1, d2; };

int failures = 0;

void check(const char* name, bool good) {
    printf("%s%s\n", good ? "ok   " : "FAIL ", name);
    if (!good) failures++;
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

    printf(failures ? "%d checks failed\n" : "the learned map lets go of what it pressed\n", failures);
    return failures ? 1 : 0;
}
