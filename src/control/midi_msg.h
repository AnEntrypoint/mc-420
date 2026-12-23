#ifndef ALOOP_MIDI_MSG_H
#define ALOOP_MIDI_MSG_H

#include <cstdint>

namespace aloop {

struct MidiMsg { uint8_t type; uint8_t channel; uint8_t d1; uint8_t d2; };

constexpr uint8_t kChannelsOnTheWire = 16;
constexpr uint8_t kMomentChannel = kChannelsOnTheWire;
constexpr uint8_t kHarmonyChannel = kChannelsOnTheWire + 1;
constexpr uint8_t kChannelsWithMeanings = kChannelsOnTheWire + 2;

}

#endif
