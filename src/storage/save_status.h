#ifndef ALOOP_SAVE_STATUS_H
#define ALOOP_SAVE_STATUS_H

#include <cstdint>

namespace aloop {

enum class PerformanceSave : uint8_t { Idle, Capturing, Done, Failed, Writing };

struct SaveStatus {
    PerformanceSave state = PerformanceSave::Idle;
    int permille = 0;
    uint32_t attempts = 0;

    bool running() const { return state == PerformanceSave::Capturing || state == PerformanceSave::Writing; }
};

constexpr const char* saveStateName(PerformanceSave s) {
    return s == PerformanceSave::Capturing ? "capturing"
         : s == PerformanceSave::Writing   ? "writing"
         : s == PerformanceSave::Done      ? "done"
         : s == PerformanceSave::Failed    ? "failed"
                                           : "idle";
}

}

#endif
