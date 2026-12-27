#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "pre_stage.h"

struct UI {
    std::map<std::string, float*> zones;
    void openVerticalBox(const char*) {}
    void closeBox() {}
    void addNumEntry(const char* n, float* p, float, float, float, float) { zones[n] = p; }
    void addCheckButton(const char* n, float* p) { zones[n] = p; }
    void addHorizontalSlider(const char* n, float* p, float, float, float, float) { zones[n] = p; }
};

int main(int argc, char** argv) {
    if (argc != 5) {
        fprintf(stderr, "usage: render <in.f32> <midi note> <out.f32> <detected.f32>\n");
        return 2;
    }
    const int kBlock = 64;
    const size_t kKeyDown = 24000;
    FILE* f = fopen(argv[1], "rb");
    if (!f) return 1;
    std::vector<float> x;
    float v;
    while (fread(&v, sizeof v, 1, f) == 1) x.push_back(v);
    fclose(f);
    const float note = (float)atof(argv[2]);
    std::unique_ptr<aloop::PreStage> stage(new aloop::PreStage());
    stage->init(48000, kBlock);
    UI ui;
    stage->buildUserInterface(&ui);
    std::vector<std::vector<float>> in(aloop::PreStage::kInputs, std::vector<float>(kBlock, 0.0f));
    std::vector<std::vector<float>> out(aloop::PreStage::kOutputs, std::vector<float>(kBlock, 0.0f));
    std::vector<float*> ip, op;
    for (auto& a : in) ip.push_back(a.data());
    for (auto& a : out) op.push_back(a.data());
    std::vector<float> y, detected;
    for (size_t at = 0; at + kBlock <= x.size(); at += kBlock) {
        for (int i = 0; i < kBlock; i++) {
            in[0][i] = x[at + i];
            in[3][i] = note;
            in[4][i] = at >= kKeyDown ? 1.0f : 0.0f;
        }
        *ui.zones["ENGAGED"] = 1.0f;
        stage->compute(kBlock, ip.data(), op.data());
        y.insert(y.end(), out[0].begin(), out[0].end());
        detected.push_back(stage->extFreqDetHz());
    }
    FILE* o = fopen(argv[3], "wb");
    if (!o) return 1;
    fwrite(y.data(), sizeof(float), y.size(), o);
    fclose(o);
    FILE* d = fopen(argv[4], "wb");
    if (!d) return 1;
    fwrite(detected.data(), sizeof(float), detected.size(), d);
    fclose(d);
    return 0;
}
