#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static int clockPort(int pid) {
    char path[64], target[128];
    snprintf(path, sizeof path, "/proc/%d/fd", pid);
    DIR* d = opendir(path);
    if (!d) return -1;
    struct dirent* e;
    while ((e = readdir(d))) {
        char link[336];
        snprintf(link, sizeof link, "%s/%s", path, e->d_name);
        const ssize_t n = readlink(link, target, sizeof target - 1);
        if (n <= 0) continue;
        target[n] = 0;
        char mode[336], info[256];
        snprintf(mode, sizeof mode, "/proc/%d/fdinfo/%s", pid, e->d_name);
        FILE* f = fopen(mode, "r");
        unsigned flags = 0;
        while (f && fgets(info, sizeof info, f)) if (sscanf(info, "flags: %o", &flags) == 1) break;
        if (f) fclose(f);
        if (strncmp(target, "/dev/snd/midi", 13) == 0 && (flags & 3u) == 1u) { closedir(d); return atoi(e->d_name); }
    }
    closedir(d);
    return -1;
}

static void waitMs(int ms) {
    const struct timespec t = {ms / 1000, (long)(ms % 1000) * 1000000L};
    nanosleep(&t, NULL);
}

int main(int argc, char** argv) {
    if (argc < 5) {
        fprintf(stderr, "usage: ko-play <aloop pid> <hold ms> <gap ms> <repeats> <channel:note[+channel:note...] | x:HEX>...\n");
        return 2;
    }
    const int pid = atoi(argv[1]), hold = atoi(argv[2]), gap = atoi(argv[3]), repeats = atoi(argv[4]);
    const int theirs = clockPort(pid);
    const int handle = (int)syscall(SYS_pidfd_open, pid, 0);
    const int port = theirs < 0 || handle < 0 ? -1 : (int)syscall(SYS_pidfd_getfd, handle, theirs, 0);
    if (port < 0) {
        fprintf(stderr, "ko-play: aloop has no MIDI clock output open\n");
        return 1;
    }
    for (int r = 0; r < repeats; r++)
        for (int i = 5; i < argc; i++)
            for (int on = 1; on >= 0; on--) {
                unsigned raw;
                if (sscanf(argv[i], "x:%x", &raw) == 1) {
                    const unsigned char byte = (unsigned char)raw;
                    if (on && write(port, &byte, 1) != 1) { perror("ko-play"); return 1; }
                    continue;
                }
                for (const char* p = argv[i]; p; p = strchr(p, '+') ? strchr(p, '+') + 1 : NULL) {
                    int channel, note;
                    if (sscanf(p, "%d:%d", &channel, &note) != 2) continue;
                    const unsigned char message[3] = {(unsigned char)((on ? 0x90 : 0x80) | (channel & 15)), (unsigned char)(note & 127), on ? 127 : 0};
                    if (write(port, message, 3) != 3) { perror("ko-play"); return 1; }
                }
                waitMs(on ? hold : gap);
            }
    return 0;
}