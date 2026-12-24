#ifndef ALOOP_RAWMIDI_STAMPS_H
#define ALOOP_RAWMIDI_STAMPS_H

#include "looper_commands.h"

#include <alsa/asoundlib.h>

#include <cstdint>
#include <ctime>

namespace aloop {

inline int64_t monotonicRawMicros() {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC_RAW, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

#if defined(SND_LIB_VERSION) && SND_LIB_VERSION >= 0x010206
inline bool readsKernelStamps(snd_rawmidi_t* in) {
    if (!in) return false;
    snd_rawmidi_params_t* params = nullptr;
    if (snd_rawmidi_params_malloc(&params) < 0) return false;
    const bool stamped = snd_rawmidi_params_current(in, params) == 0
        && snd_rawmidi_params_set_read_mode(in, params, SND_RAWMIDI_READ_TSTAMP) == 0
        && snd_rawmidi_params_set_clock_type(in, params, SND_RAWMIDI_CLOCK_MONOTONIC_RAW) == 0
        && snd_rawmidi_params(in, params) == 0;
    snd_rawmidi_params_free(params);
    return stamped;
}

inline ssize_t readWithStamp(snd_rawmidi_t* in, bool stamped, uint8_t* buf, size_t len) {
    if (!stamped) {
        const ssize_t got = snd_rawmidi_read(in, buf, len);
        if (got > 0) currentPressMicros() = monotonicRawMicros();
        return got;
    }
    timespec ts{};
    const ssize_t got = snd_rawmidi_tread(in, &ts, buf, len);
    if (got > 0) currentPressMicros() = ts.tv_sec || ts.tv_nsec ? (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000 : monotonicRawMicros();
    return got;
}
#else
inline bool readsKernelStamps(snd_rawmidi_t*) { return false; }

inline ssize_t readWithStamp(snd_rawmidi_t* in, bool, uint8_t* buf, size_t len) {
    const ssize_t got = snd_rawmidi_read(in, buf, len);
    if (got > 0) currentPressMicros() = monotonicRawMicros();
    return got;
}
#endif

}

#endif
