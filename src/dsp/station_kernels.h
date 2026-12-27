#ifndef ALOOP_STATION_KERNELS_H
#define ALOOP_STATION_KERNELS_H

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>

#include "fx_kernels.h"

namespace aloop {

constexpr int kStationSpan = 64;

inline float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

class StationNoise {
public:
    float bipolar() {
        m_state ^= m_state << 13;
        m_state ^= m_state >> 17;
        m_state ^= m_state << 5;
        return (float)(int32_t)m_state * (1.0f / 2147483648.0f);
    }
    float unipolar() { return 0.5f + 0.5f * bipolar(); }

private:
    uint32_t m_state = 2463534242u;
};

struct StationControl {
    const char* name;
    float base;
};

template <int Count>
class StationCells {
public:
    explicit StationCells(const StationControl (&controls)[Count]) : m_controls(controls) {
        for (int k = 0; k < Count; k++) m_value[k] = controls[k].base;
    }
    float* cell(const char* name) {
        for (int k = 0; k < Count; k++)
            if (!std::strcmp(m_controls[k].name, name)) return &m_value[k];
        return nullptr;
    }
    float operator[](int k) const {
        float value;
        __atomic_load(&m_value[k], &value, __ATOMIC_RELAXED);
        return value;
    }
    template <typename... K>
    [[gnu::always_inline]] bool allZero(K... k) const {
        return (std::uint32_t)((__atomic_load_n(&bits(k), __ATOMIC_RELAXED) | ...) << 1) == 0;
    }

private:
    typedef std::uint32_t __attribute__((may_alias)) Bits;
    [[gnu::always_inline]] const Bits& bits(int k) const { return *reinterpret_cast<const Bits*>(&m_value[k]); }

    const StationControl (&m_controls)[Count];
    float m_value[Count];
};

}

#endif
