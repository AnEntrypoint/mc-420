#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

namespace {

std::vector<float> readFloats(const char* path) {
    std::vector<float> v;
    std::FILE* f = std::fopen(path, "rb");
    if (!f) { std::fprintf(stderr, "compare: cannot open %s\n", path); std::exit(2); }
    float buf[4096];
    size_t n;
    while ((n = std::fread(buf, sizeof(float), 4096, f)) > 0) v.insert(v.end(), buf, buf + n);
    std::fclose(f);
    return v;
}

struct Difference {
    double peak = 0.0;
    double squaredError = 0.0;
    double squaredReference = 0.0;
    long samples = 0;
    long differing = 0;
    void add(float reference, float candidate) {
        const double d = (double)candidate - (double)reference;
        if (std::memcmp(&reference, &candidate, sizeof reference) != 0) differing++;
        if (std::fabs(d) > peak) peak = std::fabs(d);
        squaredError += d * d;
        squaredReference += (double)reference * reference;
        samples++;
    }
    static double dbfs(double x) { return x > 0.0 ? 20.0 * std::log10(x) : -999.0; }
    void print(const char* stage) const {
        const double rms = samples ? std::sqrt(squaredError / samples) : 0.0;
        const double referenceRms = samples ? std::sqrt(squaredReference / samples) : 0.0;
        std::printf("%s differing %ld of %ld peak_dbfs %.1f rms_dbfs %.1f reference_rms_dbfs %.1f\n", stage, differing, samples, dbfs(peak), dbfs(rms), dbfs(referenceRms));
    }
};

}

int main(int argc, char** argv) {
    if (argc < 6) {
        std::fprintf(stderr, "usage: compare <reference.raw> <candidate.raw> <frames> <pre channels> <post channels>\n");
        return 2;
    }
    const std::vector<float> reference = readFloats(argv[1]), candidate = readFloats(argv[2]);
    const size_t frames = (size_t)std::atoi(argv[3]), preChannels = (size_t)std::atoi(argv[4]), postChannels = (size_t)std::atoi(argv[5]);
    if (reference.size() != candidate.size()) { std::printf("length differs %zu %zu\n", reference.size(), candidate.size()); return 1; }
    const size_t blockFloats = frames * (preChannels + postChannels);
    Difference pre, post;
    for (size_t at = 0; at + blockFloats <= reference.size(); at += blockFloats) {
        for (size_t i = 0; i < frames * preChannels; i++) pre.add(reference[at + i], candidate[at + i]);
        for (size_t i = frames * preChannels; i < blockFloats; i++) post.add(reference[at + i], candidate[at + i]);
    }
    pre.print("pre");
    post.print("post");
    return 0;
}
