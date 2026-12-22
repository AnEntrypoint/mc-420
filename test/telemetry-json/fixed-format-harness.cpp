#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>
#include <system_error>
#include <vector>

static bool sameText(double value, int places) {
    char expected[512], got[512];
    const int n = std::snprintf(expected, sizeof expected, "%.*f", places, value);
    const std::to_chars_result r = std::to_chars(got, got + sizeof got, value, std::chars_format::fixed, places);
    if (n <= 0 || r.ec != std::errc() || r.ptr - got != n || std::memcmp(expected, got, (size_t)n) != 0) {
        std::printf("FAIL places %d value %a: snprintf %.*s, to_chars %.*s\n", places, value, n, expected, (int)(r.ptr - got), got);
        return false;
    }
    return true;
}

int main() {
    std::vector<double> values = {0.0, -0.0, 0.5, 1.5, 2.5, 0.05, 0.25, 0.125, 0.0625, -0.0004, 999.9995, 1e-9, 1e15, 48000.0, 2147483647.0, 16777216.0};
    std::mt19937_64 rng(2026);
    for (int i = 0; i < 400000; i++) {
        const double magnitude = std::pow(10.0, std::uniform_real_distribution<double>(-7.0, 12.0)(rng));
        const double value = std::uniform_real_distribution<double>(-1.0, 1.0)(rng) * magnitude;
        values.push_back(value);
        values.push_back((double)(float)value);
        values.push_back(std::round(value * 32.0) / 32.0);
    }
    long failures = 0;
    for (double value : values)
        for (int places = 0; places <= 5; places++)
            if (!sameText(value, places) && ++failures > 10) return 1;
    std::printf("fixed-format: %zu values at 6 precisions, %ld differ: %s\n", values.size(), failures, failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
