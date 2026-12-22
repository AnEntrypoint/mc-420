#ifndef ALOOP_SEQUENCER_VOICES_H
#define ALOOP_SEQUENCER_VOICES_H

#include "note_sequencer.h"
#include "sampler/sampler.h"

namespace aloop {

class SequencerVoices {
public:
    NoteSequencer& sequencer() { return m_sequencer; }
    const Sampler::TimedNote* notes() const { return m_notes; }
    int noteCount() const { return m_count; }

    void idle() {
        m_count = 0;
        m_timeline.forget();
    }

    template <typename Synth>
    void run(const BeatSource& source, int frames, const Sampler& sampler, Synth* synth) {
        if (!m_sequencer.needsRun()) {
            idle();
            return;
        }
        m_count = 0;
        const bool synthPlays = synth && synth->engaged();
        const BeatSpan span = m_timeline.advance(source, frames);
        Sink<Synth> sink{ *this, sampler, synth, synthPlays };
        m_sequencer.run(synthPlays ? span.aheadBy(synth->scheduleLeadSamples(frames)) : span, sink);
    }

private:
    template <typename Synth>
    struct Sink {
        SequencerVoices& voices;
        const Sampler& sampler;
        Synth* synth;
        bool synthPlays;

        NoteTarget target(int note) const {
            if (synthPlays) return NoteTarget::Pitched;
            if (sampler.drumLoaded(Sampler::keyIndex(note))) return NoteTarget::Drum;
            return sampler.playsNote(note) ? NoteTarget::Pitched : NoteTarget::None;
        }
        void noteOn(int offset, int note, int velocity) {
            voices.m_onSynth[note] = synthPlays;
            if (synthPlays) synth->scheduleNoteOn(offset, note, velocity);
            else voices.add(offset, true, note, velocity);
        }
        void noteOff(int offset, int note) {
            if (voices.m_onSynth[note] && synth) synth->scheduleNoteOff(offset, note);
            else voices.add(offset, false, note, 0);
        }
    };

    static constexpr int kMaxNotes = 256;

    void add(int offset, bool on, int note, int velocity) {
        if (m_count < kMaxNotes) m_notes[m_count++] = Sampler::TimedNote{ offset, on, (uint8_t)note, (uint8_t)velocity };
    }

    NoteSequencer m_sequencer;
    BeatTimeline m_timeline;
    Sampler::TimedNote m_notes[kMaxNotes] = {};
    int m_count = 0;
    bool m_onSynth[128] = {};
};

}
#endif
