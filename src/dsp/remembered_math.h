#ifndef ALOOP_REMEMBERED_MATH_H
#define ALOOP_REMEMBERED_MATH_H

#include <cmath>
#include <cstdint>
#include <cstring>

namespace aloop {

inline uint32_t floatBits(float x) {
    uint32_t b;
    std::memcpy(&b, &x, sizeof b);
    return b;
}

template <float (*Fn)(float)>
inline float remembered(float x) {
    static thread_local uint32_t lastIn = floatBits(1.0f);
    static thread_local float lastOut = Fn(1.0f);
    const uint32_t in = floatBits(x);
    if (in != lastIn) {
        lastOut = Fn(x);
        lastIn = in;
    }
    return lastOut;
}

inline float rememberedPow(float x, float y) {
    static thread_local uint32_t lastX = floatBits(1.0f), lastY = floatBits(1.0f);
    static thread_local float lastOut = 1.0f;
    const uint32_t a = floatBits(x), b = floatBits(y);
    if (a != lastX || b != lastY) {
        lastOut = powf(x, y);
        lastX = a;
        lastY = b;
    }
    return lastOut;
}

inline double foldOnce(double p, double length) {
    if (p >= 0.0 && p < length) return p;
    if (p >= length && p < 2.0 * length) return p - length;
    const double r = std::fmod(p, length);
    return r < 0.0 ? r + length : r;
}

}

#define ALOOP_REMEMBER_FAUST_MATH                                                   \
    namespace std {                                                                 \
    using namespace ::std;                                                          \
    inline float tan(float x) { return ::aloop::remembered<tanf>(x); }              \
    inline float sin(float x) { return ::aloop::remembered<sinf>(x); }              \
    inline float cos(float x) { return ::aloop::remembered<cosf>(x); }              \
    inline float exp(float x) { return ::aloop::remembered<expf>(x); }              \
    inline float log(float x) { return ::aloop::remembered<logf>(x); }              \
    inline float pow(float x, float y) { return ::aloop::rememberedPow(x, y); }     \
    }                                                                               \
    inline float tanhf(float x) { return ::aloop::remembered<::tanhf>(x); }

#endif
