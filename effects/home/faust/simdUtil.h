#pragma once

#include <string.h>

typedef float AloopV4f __attribute__((vector_size(16)));

static inline AloopV4f aloopLoad4(const float* p) {
    AloopV4f v;
    memcpy(&v, p, sizeof v);
    return v;
}

static inline float aloopSum4(AloopV4f v) {
    return (v[0] + v[1]) + (v[2] + v[3]);
}

static inline float aloopDot(const float* a, const float* b, int n) {
    AloopV4f s0 = {0.0f, 0.0f, 0.0f, 0.0f};
    AloopV4f s1 = s0;
    int i = 0;
    for (; i + 8 <= n; i += 8) {
        s0 += aloopLoad4(a + i) * aloopLoad4(b + i);
        s1 += aloopLoad4(a + i + 4) * aloopLoad4(b + i + 4);
    }
    float s = aloopSum4(s0 + s1);
    for (; i < n; i++) s += a[i] * b[i];
    return s;
}

static inline void aloopDotAndEnergy(const float* a, const float* b, int n, float& ab, float& aa) {
    AloopV4f sab = {0.0f, 0.0f, 0.0f, 0.0f};
    AloopV4f saa = sab;
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        AloopV4f va = aloopLoad4(a + i);
        AloopV4f vb = aloopLoad4(b + i);
        sab += va * vb;
        saa += va * va;
    }
    float xab = aloopSum4(sab), xaa = aloopSum4(saa);
    for (; i < n; i++) { xab += a[i] * b[i]; xaa += a[i] * a[i]; }
    ab = xab;
    aa = xaa;
}

static inline float aloopAbsMax(const float* x, int n) {
    const AloopV4f zero = {0.0f, 0.0f, 0.0f, 0.0f};
    AloopV4f m = zero;
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        AloopV4f a = aloopLoad4(x + i);
        a = a < zero ? -a : a;
        m = a > m ? a : m;
    }
    float p = 0.0f;
    for (int k = 0; k < 4; k++) if (m[k] > p) p = m[k];
    for (; i < n; i++) { float a = x[i] < 0.0f ? -x[i] : x[i]; if (a > p) p = a; }
    return p;
}
