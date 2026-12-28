#ifndef ALOOP_MIX_CONTROLS_H
#define ALOOP_MIX_CONTROLS_H

#include "drum_strip.h"
#include "dub_space.h"
#include "mix_punch.h"
#include "repeat_turns.h"
#include "swirl.h"

namespace aloop {

struct MixDials {
    DubSpaceDials space;
    MixPunchDials punch;
    float swirl = Swirl::kNone;
    float modRate = kSwirlRateBase;
    float drums = 1.0f;
    float cut = 0.0f;
    RepeatDials repeat;
    DrumStripDials drumStrip;
    float liveDrive = 0.0f;
    float speedGlide = 0.0f;
    float speedStop = 0.0f;
};

struct MixControl {
    const char* name;
    float& (*in)(MixDials&);
};

constexpr MixControl kMixControls[] = {
    { "fx/delay", [](MixDials& d) -> float& { return d.space.delay; } },
    { "fx/reverb", [](MixDials& d) -> float& { return d.space.reverb; } },
    { "fx/time", [](MixDials& d) -> float& { return d.space.time; } },
    { "fx/tail", [](MixDials& d) -> float& { return d.space.tail; } },
    { "fx/feedback", [](MixDials& d) -> float& { return d.space.feedback; } },
    { "fx/tone", [](MixDials& d) -> float& { return d.space.tone; } },
    { "fx/warble", [](MixDials& d) -> float& { return d.space.warble; } },
    { "fx/swirl", [](MixDials& d) -> float& { return d.swirl; } },
    { "fx/modrate", [](MixDials& d) -> float& { return d.modRate; } },
    { "throw/delay", [](MixDials& d) -> float& { return d.space.throwDelay; } },
    { "throw/reverb", [](MixDials& d) -> float& { return d.space.throwReverb; } },
    { "throw/tail", [](MixDials& d) -> float& { return d.space.throwTail; } },
    { "throw/tone", [](MixDials& d) -> float& { return d.space.throwTone; } },
    { "punch/freeze", [](MixDials& d) -> float& { return d.space.freeze; } },
    { "punch/lowcut", [](MixDials& d) -> float& { return d.punch.lowCut; } },
    { "punch/sweep", [](MixDials& d) -> float& { return d.punch.sweep; } },
    { "punch/cut", [](MixDials& d) -> float& { return d.cut; } },
    { "punch/tapestop", [](MixDials& d) -> float& { return d.punch.tapeStop; } },
    { "mix/filter", [](MixDials& d) -> float& { return d.punch.filter; } },
    { "repeat/climb", [](MixDials& d) -> float& { return d.repeat.climb; } },
    { "repeat/decay", [](MixDials& d) -> float& { return d.repeat.decay; } },
    { "repeat/chance", [](MixDials& d) -> float& { return d.repeat.chance; } },
    { "drums/level", [](MixDials& d) -> float& { return d.drums; } },
    { "drums/filter", [](MixDials& d) -> float& { return d.drumStrip.filter; } },
    { "drums/delay", [](MixDials& d) -> float& { return d.drumStrip.delay; } },
    { "drums/reverb", [](MixDials& d) -> float& { return d.drumStrip.reverb; } },
    { "drums/pitch", [](MixDials& d) -> float& { return d.drumStrip.pitch; } },
    { "drums/decay", [](MixDials& d) -> float& { return d.drumStrip.decay; } },
    { "drums/drive", [](MixDials& d) -> float& { return d.drumStrip.drive; } },
    { "live/drive", [](MixDials& d) -> float& { return d.liveDrive; } },
    { "speed/glide", [](MixDials& d) -> float& { return d.speedGlide; } },
    { "speed/stop", [](MixDials& d) -> float& { return d.speedStop; } },
};
constexpr int kMixControlCount = (int)(sizeof(kMixControls) / sizeof(kMixControls[0]));

inline float mixControlBase(const MixControl& c) {
    MixDials base;
    return c.in(base);
}

}

#endif
