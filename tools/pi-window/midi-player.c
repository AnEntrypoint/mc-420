#include <arpa/inet.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int sock;

static int loopback_sink(void) {
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons(9409);
    inet_pton(AF_INET, "127.0.0.1", &a.sin_addr);
    const int rx = socket(AF_INET, SOCK_DGRAM, 0), tx = socket(AF_INET, SOCK_DGRAM, 0);
    if (rx < 0 || tx < 0 || bind(rx, (struct sockaddr*)&a, sizeof a) != 0 || connect(tx, (struct sockaddr*)&a, sizeof a) != 0) {
        perror("loopback sink");
        exit(1);
    }
    if (fork() == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        uint8_t b[3];
        while (recv(rx, b, sizeof b, 0) >= 0) {
        }
        _exit(0);
    }
    close(rx);
    return tx;
}

static void send3(uint8_t status, uint8_t a, uint8_t b) {
    const uint8_t m[3] = {status, a, b};
    if (write(sock, m, 3) != 3) {
        perror("write");
        exit(1);
    }
}

static int64_t now_ms(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

int main(int argc, char** argv) {
    const int flood = argc > 1 ? atoi(argv[1]) : 0;
    const int cycles = argc > 2 ? atoi(argv[2]) : 2;
    static const uint8_t chord[4] = {0x30, 0x34, 0x37, 0x3b};
    struct sockaddr_in addr = {0};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(9401);
    inet_pton(AF_INET, "127.0.0.1", &addr.sin_addr);
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (connect(sock, (struct sockaddr*)&addr, sizeof addr) != 0) {
        perror("connect");
        return 1;
    }
    const int elsewhere = (flood & 8) ? loopback_sink() : -1;
    for (uint8_t dial = 0x30; dial <= 0x37; dial++) send3(0xb0, dial, 0x40);
    sleep(2);
    const int64_t start = now_ms();
    const int64_t length = (int64_t)cycles * 20000;
    long sent = 0, pads = 0;
    int single = 0, held = 0, pad = 0;
    for (int64_t tick = 0;; tick++) {
        const int64_t t = now_ms() - start;
        if (t >= length) break;
        const int64_t phase = t % 20000;
        const int wantSingle = phase < 8000;
        const int wantChord = phase >= 10000 && phase < 18000;
        if (wantSingle != single) {
            send3(wantSingle ? 0x91 : 0x81, 0x3c, wantSingle ? 0x64 : 0);
            single = wantSingle;
        }
        if (wantChord != held) {
            for (int i = 0; i < 4; i++) send3(wantChord ? 0x91 : 0x81, chord[i], wantChord ? 0x64 : 0);
            held = wantChord;
        }
        if (flood & 1) {
            send3(0xb0, (uint8_t)(0x30 + tick % 8), 0x40);
            sent++;
        }
        if (flood & 8) {
            const uint8_t m[3] = {0xb0, 0x66, 0x40};
            if (send(elsewhere, m, 3, 0) == 3) sent++;
        }
        if (flood & 4) {
            send3(0xb0, 0x66, 0x40);
            sent++;
        }
        if ((flood & 2) && tick % 25 == 0) {
            pad = !pad;
            send3(pad ? 0x90 : 0x80, 0x06, pad ? 0x7f : 0);
            pads++;
        }
        usleep(5000);
    }
    if (single) send3(0x81, 0x3c, 0);
    if (held)
        for (int i = 0; i < 4; i++) send3(0x81, chord[i], 0);
    if (pad) {
        send3(0x80, 0x06, 0);
        pads++;
    }
    if (pads % 4 == 2) {
        send3(0x90, 0x06, 0x7f);
        usleep(120000);
        send3(0x80, 0x06, 0);
    }
    sleep(1);
    printf("flood=%d cc_sent=%ld pad_messages=%ld\n", flood, sent, pads);
    return 0;
}
