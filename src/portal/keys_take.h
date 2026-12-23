#ifndef ALOOP_KEYS_TAKE_H
#define ALOOP_KEYS_TAKE_H

#include <cstdint>

namespace aloop {

constexpr uint8_t kKeysTakeChannel = 15;
constexpr uint8_t kKeysTakeOnTrialNote = 65;
constexpr uint8_t kKeysTakeKeepNote = 66;

constexpr bool isKeysTakeKey(uint8_t channel, uint8_t note) {
    return channel == kKeysTakeChannel && (note == kKeysTakeOnTrialNote || note == kKeysTakeKeepNote);
}

}

#endif
