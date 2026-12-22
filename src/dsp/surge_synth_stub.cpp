#include "surge_synth.h"

namespace aloop {

struct SurgeSynth::Impl {};

SurgeSynth::SurgeSynth() = default;
SurgeSynth::~SurgeSynth() = default;
bool SurgeSynth::init(float, int) { return false; }
bool SurgeSynth::startWorker(int, int, int) { return false; }
void SurgeSynth::noteOn(int, int) {}
void SurgeSynth::noteOff(int) {}
void SurgeSynth::scheduleNoteOn(int, int, int) {}
void SurgeSynth::scheduleNoteOff(int, int) {}
void SurgeSynth::allNotesOff() {}
void SurgeSynth::pitchBend(int) {}
void SurgeSynth::modWheel(int) {}
void SurgeSynth::sustain(bool) {}
void SurgeSynth::setDial(int, int, float) {}
void SurgeSynth::setEngaged(bool) {}
void SurgeSynth::noteGraphWork(double, double) {}
void SurgeSynth::render(float* out, int n) {
    for (int i = 0; i < n; i++) out[i] = 0.0f;
}
void SurgeSynth::setDefaultDial(int, int, float) {}
float SurgeSynth::defaultDial(int, int) { return 0.0f; }
const char* SurgeSynth::dialName(int, int) { return ""; }

}
