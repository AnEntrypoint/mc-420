#include "surge_synth.h"

namespace aloop {

struct SurgeSynth::Impl {};

SurgeSynth::SurgeSynth() = default;
SurgeSynth::~SurgeSynth() = default;
bool SurgeSynth::init(float, int) {
#ifdef ALOOP_STUB_SYNTH_IS_THERE
    m_impl = std::make_unique<Impl>();
#endif
    return ready();
}
bool SurgeSynth::startWorker(int, int, int) { return false; }
void SurgeSynth::noteOn(int, int) {}
void SurgeSynth::noteOff(int) {}
void SurgeSynth::scheduleNoteOn(int, int, int) {}
void SurgeSynth::scheduleNoteOff(int, int) {}
void SurgeSynth::allNotesOff() {}
void SurgeSynth::pitchBend(int) {}
void SurgeSynth::modWheel(int) {}
void SurgeSynth::sustain(bool) {}
void SurgeSynth::setDial(int layer, int dial, float v01) {
    if (layer < 0 || layer >= kLayers || dial < 0 || dial >= kDials) return;
    m_patch.set(synthpatch::kDialOfLayer[layer][dial], synthpatch::Patch::fromLayer(layer, dial, v01), [](int, float) {});
}
float SurgeSynth::dial(int layer, int dial) const {
    if (layer < 0 || layer >= kLayers || dial < 0 || dial >= kDials) return 0.0f;
    const int n = synthpatch::kDialOfLayer[layer][dial];
    return synthpatch::Patch::toLayer(n, m_patch.value(n));
}
void SurgeSynth::setPatchDial(int n, float v01) { m_patch.set(n, v01, [](int, float) {}); }
void SurgeSynth::recallPatch(const synthpatch::State& state) { m_patch.recall(state, [](int, float) {}); }
void SurgeSynth::sendPatchDial(int, float) {}
void SurgeSynth::setEngaged(bool) {}
void SurgeSynth::noteGraphWork(double, double) {}
void SurgeSynth::render(float* out, int n) {
    for (int i = 0; i < n; i++) out[i] = 0.0f;
}
void SurgeSynth::setDefaultDial(int, int, float) {}
float SurgeSynth::defaultDial(int layer, int dial) {
    return layer < 0 || layer >= kLayers || dial < 0 || dial >= kDials ? 0.0f : synthpatch::layerDefaults[layer][dial];
}
const char* SurgeSynth::dialName(int, int) { return ""; }

}
