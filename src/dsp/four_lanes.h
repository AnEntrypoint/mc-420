#ifndef ALOOP_FOUR_LANES_H
#define ALOOP_FOUR_LANES_H

#include <cstdint>
#include <cstring>

namespace aloop {

typedef float FourFloats __attribute__((vector_size(16)));

inline FourFloats fourAt(const float* x) {
    FourFloats v;
    std::memcpy(&v, x, sizeof v);
    return v;
}

inline float productOfEights(const float* a, const float* b, int n) {
    FourFloats low = {}, high = {};
    for (int i = 0; i + 8 <= n; i += 8) {
        low += fourAt(a + i) * fourAt(b + i);
        high += fourAt(a + i + 4) * fourAt(b + i + 4);
    }
    low += high;
    return low[0] + low[1] + low[2] + low[3];
}

inline float powerSum(const float* x, int n) {
    const int whole = n & ~7;
    float sum = productOfEights(x, x, whole);
    for (int i = whole; i < n; i++) sum += x[i] * x[i];
    return sum;
}

struct FourTaps {
    FourFloats before, here, after, beyond;
};

inline FourTaps crosswise(const float* a, const float* b, const float* c, const float* d) {
    const FourFloats va = fourAt(a), vb = fourAt(b), vc = fourAt(c), vd = fourAt(d);
    const FourFloats abLow = __builtin_shufflevector(va, vb, 0, 4, 1, 5), cdLow = __builtin_shufflevector(vc, vd, 0, 4, 1, 5);
    const FourFloats abHigh = __builtin_shufflevector(va, vb, 2, 6, 3, 7), cdHigh = __builtin_shufflevector(vc, vd, 2, 6, 3, 7);
    return { __builtin_shufflevector(abLow, cdLow, 0, 1, 4, 5), __builtin_shufflevector(abLow, cdLow, 2, 3, 6, 7),
             __builtin_shufflevector(abHigh, cdHigh, 0, 1, 4, 5), __builtin_shufflevector(abHigh, cdHigh, 2, 3, 6, 7) };
}

}

#endif
