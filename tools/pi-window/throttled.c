#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define PROPERTY_IOCTL _IOWR(100, 0, char*)
#define TAG_GET_THROTTLED 0x00030046u
#define TAG_GET_TEMPERATURE 0x00030006u
#define TAG_GET_CLOCK_MEASURED 0x00030047u
#define ARM_CLOCK 3u

static int property(int fd, uint32_t tag, uint32_t id, uint32_t* value) {
    uint32_t message[8] __attribute__((aligned(16))) = {sizeof message, 0, tag, 8, 0, id, 0, 0};
    if (ioctl(fd, PROPERTY_IOCTL, message) < 0 || message[1] != 0x80000000u) return -1;
    value[0] = message[5];
    value[1] = message[6];
    return 0;
}

int main(void) {
    const int fd = open("/dev/vcio", 0);
    if (fd < 0) {
        perror("/dev/vcio");
        return 1;
    }
    uint32_t flags[2], temperature[2], clock[2];
    const int failed = property(fd, TAG_GET_THROTTLED, 0, flags) | property(fd, TAG_GET_TEMPERATURE, 0, temperature) |
                       property(fd, TAG_GET_CLOCK_MEASURED, ARM_CLOCK, clock);
    close(fd);
    if (failed) {
        fprintf(stderr, "mailbox property call failed\n");
        return 1;
    }
    printf("throttled=0x%x temp_milliC=%u arm_measured_hz=%u\n", flags[0], temperature[1], clock[1]);
    return 0;
}
