#pragma once

namespace aloop {

class DrumBus {
public:
    virtual ~DrumBus() = default;
    virtual bool resting() const = 0;
    virtual void process(float *drums, const float *level, int frames) = 0;
};

}
