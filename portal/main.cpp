#include "server.h"

#include <sched.h>
#include <sys/resource.h>

#include <csignal>
#include <cstdlib>
#include <cstring>

namespace {
volatile bool g_keep = true;
void onSignal(int) { g_keep = false; }

void yieldToSound() {
    constexpr int kNice = 10;
    constexpr int kFreeCoreOfFour = 0;
    setpriority(PRIO_PROCESS, 0, kNice);
    const int score = open("/proc/self/oom_score_adj", O_WRONLY | O_CLOEXEC);
    if (score >= 0) {
        const ssize_t put = write(score, "1000", 4);
        (void)put;
        close(score);
    }
    if (sysconf(_SC_NPROCESSORS_CONF) < 4) return;
    cpu_set_t cores;
    CPU_ZERO(&cores);
    CPU_SET(kFreeCoreOfFour, &cores);
    sched_setaffinity(0, sizeof cores, &cores);
}
}

int main(int argc, char** argv) {
    portal::Options options;
    bool restore = false, background = false;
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
        else if (flag == "--background") background = value == "yes";
        else if (flag == "--reboot") options.reboot = value;
    }
    if (restore) {
        portal::Documents::restoreAtBoot(options.places);
        return 0;
    }
    if (background) yieldToSound();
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
