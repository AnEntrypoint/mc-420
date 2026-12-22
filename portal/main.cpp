#include "server.h"

#include <csignal>
#include <cstdlib>
#include <cstring>

namespace {
volatile bool g_keep = true;
void onSignal(int) { g_keep = false; }
}

int main(int argc, char** argv) {
    portal::Options options;
    bool restore = false;
    for (int i = 1; i < argc; i++) {
        const std::string flag = argv[i];
        if (flag == "restore") { restore = true; continue; }
        if (i + 1 >= argc) break;
        const std::string value = argv[++i];
        if (flag == "--port") options.port = atoi(value.c_str());
        else if (flag == "--status-port") options.statusPort = atoi(value.c_str());
        else if (flag == "--etc") options.places.etc = value;
        else if (flag == "--run") options.places.run = value;
        else if (flag == "--drive") options.places.drive = value;
        else if (flag == "--web") options.places.web = value;
        else if (flag == "--media") options.places.bootMedia = { value };
        else if (flag == "--restart-sound") options.restartSound = value;
        else if (flag == "--reboot") options.reboot = value;
    }
    if (restore) {
        portal::Documents::restoreAtBoot(options.places);
        return 0;
    }
    struct sigaction quit{};
    quit.sa_handler = onSignal;
    sigaction(SIGINT, &quit, nullptr);
    sigaction(SIGTERM, &quit, nullptr);
    signal(SIGPIPE, SIG_IGN);
    portal::Server server(options);
    if (!server.start()) return 1;
    server.run(g_keep);
    return 0;
}
