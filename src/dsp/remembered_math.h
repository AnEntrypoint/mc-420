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

constexpr uint32_t kPlusZeroBits = 0x00000000u;
constexpr uint32_t kPlusOneBits = 0x3f800000u;

struct TanOf {
    static float of(float x) { return tanf(x); }
    static constexpr uint32_t exactIn = kPlusZeroBits;
    static constexpr float exactOut = 0.0f;
};
struct SinOf {
    static float of(float x) { return sinf(x); }
    static constexpr uint32_t exactIn = kPlusZeroBits;
    static constexpr float exactOut = 0.0f;
};
struct CosOf {
    static float of(float x) { return cosf(x); }
    static constexpr uint32_t exactIn = kPlusZeroBits;
    static constexpr float exactOut = 1.0f;
};
struct ExpOf {
    static float of(float x) { return expf(x); }
    static constexpr uint32_t exactIn = kPlusZeroBits;
    static constexpr float exactOut = 1.0f;
};
struct LogOf {
    static float of(float x) { return logf(x); }
    static constexpr uint32_t exactIn = kPlusOneBits;
    static constexpr float exactOut = 0.0f;
};
struct TanhOf {
    static float of(float x) { return ::tanhf(x); }
    static constexpr uint32_t exactIn = kPlusZeroBits;
    static constexpr float exactOut = 0.0f;
};

struct RememberedOne {
    uint32_t in;
    float out;
};

struct RememberedTwo {
    uint32_t x;
    uint32_t y;
    float out;
};

constexpr int kSharedSite = -1;

template <class Fn, int Site>
inline float rememberedAt(float x) {
    static thread_local RememberedOne last = {Fn::exactIn, Fn::exactOut};
    const uint32_t in = floatBits(x);
    if (in != last.in) {
        last.out = Fn::of(x);
        last.in = in;
    }
    return last.out;
}

template <int Site>
inline float rememberedPowAt(float x, float y) {
    static thread_local RememberedTwo last = {kPlusOneBits, kPlusOneBits, 1.0f};
    const uint32_t a = floatBits(x), b = floatBits(y);
    if (a != last.x || b != last.y) {
        last.out = powf(x, y);
        last.x = a;
        last.y = b;
    }
    return last.out;
}

inline float rememberedPow(float x, float y) { return rememberedPowAt<kSharedSite>(x, y); }

template <float (*Fn)(float)>
inline float remembered(float x) {
    struct Filled {
        uint32_t in;
        float out;
        bool filled;
    };
    static thread_local Filled last = {0u, 0.0f, false};
    const uint32_t in = floatBits(x);
    if (!last.filled || in != last.in) {
        last.out = Fn(x);
        last.in = in;
        last.filled = true;
    }
    return last.out;
}

inline double foldOnce(double p, double length) {
    if (p >= 0.0 && p < length) return p;
    if (p >= length && p < 2.0 * length) return p - length;
    const double r = std::fmod(p, length);
    return r < 0.0 ? r + length : r;
}

}

#define ALOOP_REMEMBER_FAUST_MATH                                                                       \
    namespace std {                                                                                     \
    using namespace ::std;                                                                              \
    inline float tan(float x) { return ::aloop::rememberedAt<::aloop::TanOf, ::aloop::kSharedSite>(x); } \
    inline float sin(float x) { return ::aloop::rememberedAt<::aloop::SinOf, ::aloop::kSharedSite>(x); } \
    inline float cos(float x) { return ::aloop::rememberedAt<::aloop::CosOf, ::aloop::kSharedSite>(x); } \
    inline float exp(float x) { return ::aloop::rememberedAt<::aloop::ExpOf, ::aloop::kSharedSite>(x); } \
    inline float log(float x) { return ::aloop::rememberedAt<::aloop::LogOf, ::aloop::kSharedSite>(x); } \
    inline float pow(float x, float y) { return ::aloop::rememberedPow(x, y); }                         \
    }                                                                                                   \
    inline float tanhf(float x) { return ::aloop::rememberedAt<::aloop::TanhOf, ::aloop::kSharedSite>(x); }

#endif
