#include "../../src/dsp/note_sequencer.h"

#include <cstdio>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <vector>

using namespace aloop;

static int failures = 0;
static void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) failures++;
}

constexpr int kFrames = 64;
constexpr double kRate = 48000.0;

struct Heard { long long sample; bool on; int note; int velocity; double beat; double beatsPerSample; };

struct Rig {
    std::unique_ptr<NoteSequencer> seq = std::make_unique<NoteSequencer>();
    BeatTimeline timeline;
    std::set<int> drums;
    bool pitched = true;
    double bpm = 120.0;
    double loopBeats = 4.0;
    double phase = 0.0;
    double turnedBeats = 0.0;
    bool created = true;
    bool link = false;
    double linkJitterSamples = 0.0;
    std::mt19937 jitter{ 11 };
    long long sample = 0;
    std::vector<Heard> heard;
    struct SpanSeen { long long sample; double start; double perSample; int frames; };
    std::vector<SpanSeen> spans;
    std::map<int, int> balance;
    std::vector<std::tuple<double, int, float>> sound;

    struct Sink {
        Rig& rig;
        double beat, perSample;
        NoteTarget target(int note) const { return rig.drums.count(note) ? NoteTarget::Drum : rig.pitched ? NoteTarget::Pitched : NoteTarget::None; }
        void noteOn(int offset, int note, int velocity) { rig.heard.push_back({ rig.sample + offset, true, note, velocity, beat + offset * perSample, perSample }); rig.balance[note]++; }
        void noteOff(int offset, int note) { rig.heard.push_back({ rig.sample + offset, false, note, 0, beat + offset * perSample, perSample }); rig.balance[note] = 0; }
    };

    double perSample() const { return bpm / 60.0 / kRate; }
    double beat() const { return turnedBeats + phase; }

    void block() {
        BeatSource src;
        if (link) {
            const double offsetSamples = linkJitterSamples * (2.0 * (double)(jitter() % 1001) / 1000.0 - 1.0);
            src.haveLink = true;
            src.linkBeat = beat() + offsetSamples * perSample();
            src.linkBeatsPerSample = perSample();
        } else {
            src.haveLoop = true;
            src.loopJustCreated = created;
            src.loopPhaseBeats = phase;
            src.loopBeats = loopBeats;
            src.loopBeatsPerSample = perSample();
            if (created) turnedBeats = loopBeats;
            created = false;
        }
        const BeatSpan span = timeline.advance(src, kFrames);
        spans.push_back({ sample, span.start, span.beatsPerSample, span.frames });
        Sink sink{ *this, beat(), perSample() };
        seq->run(span, sink);
        int lane; float v;
        while (seq->nextSoundPoint(lane, v)) sound.push_back({ beat(), lane, v });
        step(kFrames);
    }
    void step(int frames) {
        phase += frames * perSample();
        while (phase >= loopBeats) { phase -= loopBeats; turnedBeats += loopBeats; }
        sample += frames;
    }
    void stall(int frames) { step(frames); }
    void untilBeat(double b) { while (beat() < b) block(); }
    void dial(int page, int d, float v) { seq->moveDial(playLane(page, d), v); }
    std::vector<Heard> onsets() const { std::vector<Heard> o; for (auto& h : heard) if (h.on) o.push_back(h); return o; }
};

static void repeatStaysOnTheGridForThirtyMinutes(int rate, bool drums) {
    Rig r;
    if (drums) r.drums = { 48, 50, 52 };
    r.block();
    r.seq->setMode(PlayMode::Repeat);
    r.dial(kArpPage, kArpRate, choiceCentre(rate, kArpRates));
    for (int n : { 48, 50, 52 }) r.seq->keyDown(n, 100);
    std::mt19937 rng(rate);
    r.block();
    const size_t skip = r.heard.size();
    const double firstBeat = r.beat();
    const long long end = (long long)(30 * 60 * kRate);
    double nextChange = firstBeat + 16;
    while (r.sample < end) {
        if (r.beat() > nextChange) { r.bpm = 70.0 + (double)(rng() % 1100) / 10.0; nextChange = r.beat() + 8 + rng() % 40; }
        r.block();
    }
    const double lastBeat = r.beat();
    const double step = (double)kArpRateTicks[rate] / kTicksPerBeat;
    double worst = 0.0;
    std::map<long long, int> perStep;
    for (size_t i = skip; i < r.heard.size(); i++) {
        const Heard& h = r.heard[i];
        if (!h.on) continue;
        const long long k = std::llround(h.beat / step);
        worst = std::max(worst, std::fabs(h.beat - (double)k * step) / h.beatsPerSample);
        perStep[k]++;
    }
    const long long want = (long long)std::ceil(lastBeat / step - 1e-9) - (long long)std::ceil(firstBeat / step - 1e-9);
    bool each = true;
    for (auto& s : perStep) each = each && s.second == (drums ? 3 : 1);
    char what[200];
    std::snprintf(what, sizeof what, "%s at %.4f beats, 30 min with tempo changes: %zu of %lld steps struck once, worst %.3f samples from the loop clock", drums ? "note repeat on three pads" : "arp on three keys", step, perStep.size(), want, worst);
    check(each && (long long)perStep.size() == want && worst < 1.0, what);
    check(r.seq->worstLateSamples() < 1.0f, "every onset sits within one sample after its beat");
}

static std::vector<int> arpNotes(ArpDirection direction, int octaves, std::vector<int> keys, int count) {
    Rig r;
    r.block();
    r.seq->setMode(PlayMode::Repeat);
    r.dial(kArpPage, kArpDirection, choiceCentre((int)direction, kArpDirections));
    r.dial(kArpPage, kArpOctaves, choiceCentre(octaves - 1, kArpMaxOctaves));
    for (int k : keys) r.seq->keyDown(k, 100);
    while ((int)r.onsets().size() < count) r.block();
    std::vector<int> notes;
    for (auto& h : r.onsets()) notes.push_back(h.note);
    notes.resize((size_t)count);
    return notes;
}

static void arpDirections() {
    check(arpNotes(ArpDirection::Up, 1, { 64, 60, 67 }, 6) == std::vector<int>{ 60, 64, 67, 60, 64, 67 }, "up plays the held keys low to high");
    check(arpNotes(ArpDirection::Down, 1, { 64, 60, 67 }, 4) == std::vector<int>{ 67, 64, 60, 67 }, "down plays high to low");
    check(arpNotes(ArpDirection::UpDown, 1, { 64, 60, 67 }, 6) == std::vector<int>{ 60, 64, 67, 64, 60, 64 }, "up and down turns without repeating the ends");
    check(arpNotes(ArpDirection::AsPlayed, 1, { 64, 60, 67 }, 4) == std::vector<int>{ 64, 60, 67, 64 }, "as played keeps the pressing order");
    check(arpNotes(ArpDirection::Up, 2, { 60, 64 }, 5) == std::vector<int>{ 60, 64, 72, 76, 60 }, "two octaves climb one octave up");
    const std::vector<int> random = arpNotes(ArpDirection::Random, 1, { 60, 64, 67 }, 60);
    check(std::set<int>(random.begin(), random.end()).size() == 3, "random reaches every held key");
}

static void latchHoldsUntilTheNextChord() {
    Rig r;
    r.block();
    r.seq->setMode(PlayMode::Repeat);
    r.dial(kArpPage, kArpLatch, 1.0f);
    r.seq->keyDown(60, 100); r.seq->keyDown(64, 100);
    r.untilBeat(6);
    r.seq->keyUp(60); r.seq->keyUp(64);
    r.block();
    r.heard.clear();
    r.untilBeat(8);
    check(r.onsets().size() >= 7, "latched keys keep playing after release");
    r.seq->keyDown(72, 100);
    r.block(); r.heard.clear();
    r.untilBeat(9);
    bool only = !r.onsets().empty();
    for (auto& h : r.onsets()) only = only && h.note == 72;
    check(only, "a new chord replaces the latched one");
    r.seq->keyUp(72);
    r.block();
    r.dial(kArpPage, kArpLatch, 0.0f);
    r.block(); r.block(); r.heard.clear();
    r.untilBeat(10);
    check(r.onsets().empty(), "latch off lets go of released keys");
}

struct PassNote { double at; int note; int velocity; double length; };

static std::vector<PassNote> passOf(const Rig& r, double base, double len) {
    std::vector<PassNote> out;
    for (size_t i = 0; i < r.heard.size(); i++) {
        const Heard& h = r.heard[i];
        if (!h.on || h.beat < base - 0.002 || h.beat >= base + len - 0.002) continue;
        double end = -1;
        for (size_t j = i + 1; j < r.heard.size(); j++) if (!r.heard[j].on && r.heard[j].note == h.note) { end = r.heard[j].beat; break; }
        out.push_back({ h.beat - base, h.note, h.velocity, end - h.beat });
    }
    return out;
}

static void sequenceRepeatsForAHundredPasses() {
    Rig r;
    r.drums = { 48, 49 };
    r.block();
    r.seq->setMode(PlayMode::Sequence);
    r.untilBeat(16);
    std::mt19937 rng(5);
    struct Press { double at; double length; int note; int velocity; };
    std::vector<Press> presses;
    for (int i = 0; i < 40; i++) presses.push_back({ 16.05 + i * 0.39, 0.1 + (rng() % 20) / 100.0, i % 3 == 0 ? 48 : 60 + (int)(rng() % 12), 40 + (int)(rng() % 80) });
    const int cutoff = soundLane(SoundBank::Dub, 5), gate = playLane(kSequencePage, kSeqAccent);
    std::vector<std::pair<double, float>> cutoffCurve, gateCurve;
    size_t next = 0;
    std::vector<Press> down;
    double nextDial = 18.0;
    while (r.beat() < 32.0) {
        while (next < presses.size() && presses[next].at <= r.beat()) { r.seq->keyDown(presses[next].note, presses[next].velocity); down.push_back(presses[next++]); }
        for (size_t i = 0; i < down.size();) {
            if (down[i].at + down[i].length <= r.beat()) { r.seq->keyUp(down[i].note); down.erase(down.begin() + (long)i); } else i++;
        }
        if (r.beat() >= nextDial && nextDial < 26.0) {
            const float v = (float)((nextDial - 18.0) / 8.0);
            r.seq->moveDial(cutoff, v);
            r.seq->moveDial(gate, v * 0.0f);
            cutoffCurve.push_back({ r.beat() - 16.0, v });
            gateCurve.push_back({ r.beat() - 16.0, 0.0f });
            nextDial += 0.05;
        }
        r.block();
    }
    const std::vector<PassNote> played = passOf(r, 16.0, 16.0);
    check(played.size() == presses.size(), "every press sounds once while it is captured (" + std::to_string(played.size()) + " of " + std::to_string(presses.size()) + ")");
    r.seq->setMode(PlayMode::Free);
    r.sound.clear();
    r.block();
    const uint32_t sortsBeforePasses = r.seq->orderSorts();
    double worstNote = 0.0, worstLength = 0.0, worstDial = 0.0;
    bool same = true, sameDial = true;
    for (int pass = 2; pass < 102; pass++) {
        const double base = pass * 16.0;
        while (!r.heard.empty() && r.heard.front().beat < base - 0.002) r.heard.erase(r.heard.begin());
        while (!r.sound.empty() && std::get<0>(r.sound.front()) < base - 0.01) r.sound.erase(r.sound.begin());
        r.bpm = 80.0 + (pass * 37) % 90;
        if (pass % 7 == 3) { r.untilBeat(base + 5.0); r.stall(480); }
        r.untilBeat(base + 16.0 - 0.002);
        for (int i = 0; i < 40; i++) r.block();
        const std::vector<PassNote> now = passOf(r, base, 16.0);
        if (now.size() != played.size()) { same = false; std::printf("     pass %d: %zu notes\n", pass, now.size()); break; }
        for (size_t i = 0; i < now.size(); i++) {
            same = same && now[i].note == played[i].note && now[i].velocity == played[i].velocity;
            const bool afterStall = pass % 7 == 3;
            if (!afterStall) worstNote = std::max(worstNote, std::fabs(now[i].at - played[i].at) * 1000.0);
            if (!afterStall) worstLength = std::max(worstLength, std::fabs(now[i].length - played[i].length) * 1000.0);
        }
        std::vector<std::pair<double, float>> curve;
        for (auto& [b, lane, v] : r.sound) if (lane == cutoff && b >= base - 0.01 && b < base + 16.0 - 0.01) curve.push_back({ b - base, v });
        sameDial = sameDial && curve.size() == cutoffCurve.size();
        for (size_t i = 0; i < std::min(curve.size(), cutoffCurve.size()); i++) {
            sameDial = sameDial && std::fabs(curve[i].second - cutoffCurve[i].second) < 1e-4;
            if (pass % 7 != 3) worstDial = std::max(worstDial, std::fabs(curve[i].first - cutoffCurve[i].first) * 1000.0);
        }
    }
    char what[240];
    std::snprintf(what, sizeof what, "100 passes through tempo changes and 10 ms stalls replay the same %zu notes, at most %.2f thousandths of a beat off, lengths %.2f", played.size(), worstNote, worstLength);
    check(same && worstNote < 1.2 && worstLength < 4.5, what);
    std::snprintf(what, sizeof what, "the cutoff curve replays its %zu points on every pass, at most %.2f thousandths of a beat off", cutoffCurve.size(), worstDial);
    check(sameDial && worstDial < 6.0, what);
    const uint32_t sortsDuringPasses = r.seq->orderSorts() - sortsBeforePasses;
    std::snprintf(what, sizeof what, "replaying %zu accent points a pass for 100 passes re-sorts the notes %u times: accent cannot change their order", gateCurve.size(), sortsDuringPasses);
    check(sortsDuringPasses == 0, what);
    r.dial(kSequencePage, kSeqSwing, 0.9f);
    r.block();
    check(r.seq->orderSorts() - sortsBeforePasses == 1, "a swing change re-sorts the notes once");
}

static void quantizedNotesDoNotDouble() {
    Rig r;
    r.drums = { 48 };
    r.block();
    r.seq->setMode(PlayMode::Sequence);
    r.dial(kSequencePage, kSeqQuantize, 1.0f);
    r.untilBeat(16.14);
    r.seq->keyDown(48, 100); r.block(); r.seq->keyUp(48);
    r.untilBeat(20);
    check(r.onsets().size() == 1, "a note quantised later than it was played does not sound twice in its own pass");
    r.untilBeat(33);
    const auto o = r.onsets();
    check(o.size() == 2 && std::fabs(o[1].beat - 32.25) < 0.001, "it sounds on the grid in the next pass");
}

static void quantizedNearTheWrapStaysInTheNextPass() {
    Rig r;
    r.drums = { 48 };
    r.block();
    r.seq->setMode(PlayMode::Sequence);
    r.dial(kSequencePage, kSeqQuantize, 1.0f);
    r.untilBeat(31.95);
    r.seq->keyDown(48, 100); r.block(); r.seq->keyUp(48);
    r.untilBeat(40);
    check(r.onsets().size() == 1, "a note just before the wrap that quantises onto beat 1 is not struck again at once");
    r.untilBeat(49);
    const auto o = r.onsets();
    check(o.size() == 2 && std::fabs(o[1].beat - 48.0) < 0.001, "it lands on beat 1 of the following pass");
}

static void stopAndClear() {
    Rig r;
    r.block();
    r.seq->setMode(PlayMode::Sequence);
    r.untilBeat(5);
    r.seq->keyDown(60, 100); r.untilBeat(5.5); r.seq->keyUp(60);
    r.dial(kSequencePage, kSeqLength, choiceCentre(5, kSequenceLengthCount));
    r.block();
    r.seq->stop(); r.block(); r.heard.clear();
    r.untilBeat(14);
    check(r.onsets().empty() && r.seq->publishedNotes() == 1, "stop silences the pattern and keeps it");
    r.seq->resume(); r.untilBeat(22);
    check(r.onsets().size() == 1 && std::fabs(r.onsets()[0].beat - 21.0) < 0.001, "resume plays it on the same beat of the timeline");
    r.dial(kArpPage, kArpAccent, 0.9f);
    r.seq->clear(); r.seq->setMode(PlayMode::Free); r.block(); r.heard.clear();
    NotePattern defaults{}; resetPattern(defaults);
    check(r.seq->pattern().empty() && std::memcmp(r.seq->pattern().dial, defaults.dial, sizeof defaults.dial) == 0, "clear empties the pattern and restores every parameter");
    r.block();
    check(!r.seq->needsRun(), "free play with no pattern leaves nothing to run");
}

static void patternsAreHandedOverAndStored() {
    Rig r;
    r.block();
    r.seq->setMode(PlayMode::Sequence);
    for (int i = 0; i < 30; i++) { r.untilBeat(5 + i * 0.3); r.seq->keyDown(50 + i, 90); r.block(); r.seq->keyUp(50 + i); r.seq->moveDial(soundLane(SoundBank::Synth, i % 8), (float)i / 30.0f); }
    r.block();
    NotePattern got;
    check(r.seq->requestSnapshot() && !r.seq->takeSnapshot(got), "a snapshot waits for the audio block");
    r.block();
    check(r.seq->takeSnapshot(got) && std::memcmp(&got, &r.seq->pattern(), sizeof got) == 0, "a snapshot equals the live pattern");
    std::vector<uint8_t> bytes(kMaxPatternBytes);
    const size_t n = writePattern(got, bytes.data(), bytes.size());
    NotePattern back;
    std::vector<uint8_t> again(kMaxPatternBytes);
    check(n == patternBytes(got) && readPattern(bytes.data(), n, back) && writePattern(back, again.data(), again.size()) == n && std::equal(again.begin(), again.begin() + (long)n, bytes.begin()), "writing and reading a pattern returns it");
    check(!readPattern(bytes.data(), n - 1, back), "a truncated pattern is refused");
    bytes[0] ^= 1;
    check(!readPattern(bytes.data(), n, back), "a foreign file is refused");
    Rig other;
    other.block();
    other.seq->loadPattern(got);
    other.untilBeat(36);
    check(other.onsets().size() >= 30 && other.seq->publishedNotes() == 30, "a loaded pattern plays in free mode");
}

static void everyDialReachesItsParameter() {
    for (int page = 0; page < kPlayPages; page++)
        for (int d = 0; d < kPlayDials; d++) {
            NotePattern p; resetPattern(p);
            float v[kPlayDials];
            for (int i = 0; i < kPlayDials; i++) v[i] = unpackUnit(p.dial[page][i]);
            auto bytesAt = [&](float x) {
                v[d] = x;
                std::string s;
                if (page == kArpPage) { ArpSettings a = arpSettings(v); s = std::to_string(a.stepTicks) + "," + std::to_string(a.gate) + "," + std::to_string(a.swing) + "," + std::to_string(a.octaves) + "," + std::to_string((int)a.direction) + "," + std::to_string(a.latch) + "," + std::to_string(a.accent) + "," + std::to_string(a.transpose); }
                else { SequenceSettings a = sequenceSettings(v); s = std::to_string(a.lengthTicks) + "," + std::to_string(a.gateScale) + "," + std::to_string(a.swing) + "," + std::to_string(a.quantize) + "," + std::to_string(a.gridTicks) + "," + std::to_string(a.capture) + "," + std::to_string(a.accent) + "," + std::to_string(a.transpose); }
                return s;
            };
            check(bytesAt(0.0f) != bytesAt(1.0f), std::string(page == kArpPage ? "arp" : "sequence") + " dial " + std::to_string(d + 1) + " changes its parameter");
        }
}

static void aNewFirstLoopPlaysThePatternAtOnce() {
    Rig r;
    r.block();
    r.seq->setMode(PlayMode::Sequence);
    const int lane = soundLane(SoundBank::Dub, 1);
    for (double at : { 100.0, 106.0 }) {
        r.untilBeat(at);
        r.seq->keyDown(60, 100);
        r.seq->moveDial(lane, at == 100.0 ? 0.25f : 0.75f);
        r.untilBeat(at + 0.5);
        r.seq->keyUp(60);
    }
    r.untilBeat(108.0);
    r.seq->keyDown(62, 100);
    r.untilBeat(109.0);
    r.created = true;
    r.phase = 0.0;
    r.loopBeats = 2.0;
    r.block();
    r.untilBeat(3.0);
    r.seq->keyUp(62);
    r.block();
    r.heard.clear();
    r.sound.clear();
    r.untilBeat(31.9);
    int notes = 0;
    for (auto& h : r.onsets()) notes += h.note == 60 ? 1 : 0;
    check(notes == 4 && r.sound.size() == 4, "a pattern recorded at beat 100 plays from the first pass after a new first loop restarts the beat count");
    const NotePattern& p = r.seq->pattern();
    bool whole = false;
    for (int i = 0; i < p.noteCount; i++) whole = whole || (p.notes[i].note == 62 && std::abs((int)p.notes[i].lengthTicks - 2 * kTicksPerBeat) < 8);
    check(whole, "a key held across the restart keeps its length");
}

static Rig& onSoloLink(Rig& r, double startBeat) {
    r.link = true;
    r.loopBeats = 1.0e12;
    r.turnedBeats = startBeat;
    r.phase = 0.0;
    return r;
}

static double worstTempoStep(const Rig& r) {
    double worst = 0.0;
    for (size_t i = 1; i < r.spans.size(); i++) {
        const Rig::SpanSeen& a = r.spans[i - 1];
        const Rig::SpanSeen& b = r.spans[i];
        if (b.sample - a.sample != a.frames) continue;
        worst = std::max(worst, std::fabs((b.start - a.start) / ((double)a.frames * a.perSample) - 1.0));
    }
    return worst;
}

static void soloLinkArpLandsOnLinkSixteenths() {
    Rig r;
    onSoloLink(r, 1234.371);
    r.block();
    r.seq->setMode(PlayMode::Repeat);
    for (int n : { 60, 64 }) r.seq->keyDown(n, 100);
    const long long end = r.sample + (long long)(20 * kRate);
    while (r.sample < end) r.block();
    std::map<long long, int> perStep;
    double worst = 0.0;
    for (auto& h : r.onsets()) {
        const long long k = std::llround(h.beat / 0.25);
        worst = std::max(worst, std::fabs(h.beat - (double)k * 0.25) / h.beatsPerSample);
        perStep[k]++;
    }
    bool each = true;
    for (auto& s : perStep) each = each && s.second == 1;
    char what[200];
    std::snprintf(what, sizeof what, "with no loop and no peer the arp follows the solo Link timeline: %zu sixteenths struck once, worst %.3f samples from the Link grid", perStep.size(), worst);
    check(each && perStep.size() >= 159 && worst < 1.0, what);
}

static void subBlockLinkJitterIsPulledNotSkipped() {
    Rig r;
    onSoloLink(r, 40.0);
    r.linkJitterSamples = 30.0;
    r.block();
    r.seq->setMode(PlayMode::Repeat);
    r.seq->keyDown(60, 100);
    const long long end = r.sample + (long long)(20 * kRate);
    while (r.sample < end) r.block();
    std::map<long long, int> perStep;
    double worst = 0.0;
    for (auto& h : r.onsets()) {
        const long long k = std::llround(h.beat / 0.25);
        worst = std::max(worst, std::fabs(h.beat - (double)k * 0.25) / h.beatsPerSample);
        perStep[k]++;
    }
    bool each = true;
    for (auto& s : perStep) each = each && s.second == 1;
    char what[220];
    std::snprintf(what, sizeof what, "Link reads jittering by 30 samples are pulled in at 1 %% a block: %u skips, every sixteenth struck once, worst %.2f samples off, tempo within %.3f %%", r.seq->skips(), worst, worstTempoStep(r) * 100.0);
    check(r.seq->skips() == 0 && each && worst < 30.0 && worstTempoStep(r) < 0.01, what);
}

static void aStallSkipsLikeTheLoops(int rate, double stallMs, bool link) {
    Rig r;
    r.drums = { 48, 50, 52 };
    if (link) onSoloLink(r, 77.0);
    else r.loopBeats = 16.0;
    r.block();
    r.seq->setMode(PlayMode::Repeat);
    r.dial(kArpPage, kArpRate, choiceCentre(rate, kArpRates));
    for (int n : { 48, 50, 52, 60, 64 }) r.seq->keyDown(n, 100);
    const double start = r.beat();
    r.untilBeat(start + 2.0);
    const int lost = (int)std::lround(stallMs * kRate / 1000.0);
    r.stall(lost);
    r.untilBeat(start + 6.0);
    const double step = (double)kArpRateTicks[rate] / kTicksPerBeat;
    std::map<std::pair<long long, int>, int> perStepNote, perSampleNote;
    double worstLate = 0.0;
    for (auto& h : r.onsets()) {
        const long long k = (long long)std::floor(h.beat / step + 1.0e-9);
        worstLate = std::max(worstLate, (h.beat - (double)k * step) / h.beatsPerSample);
        perStepNote[{ k, h.note }]++;
        perSampleNote[{ h.sample, h.note }]++;
    }
    int stackedOnSample = 0, twicePerStep = 0;
    for (auto& s : perSampleNote) stackedOnSample += s.second > 1;
    for (auto& s : perStepNote) twicePerStep += s.second > 1;
    const double tempo = worstTempoStep(r);
    char what[260];
    std::snprintf(what, sizeof what, "a %.0f ms stall at 1/%d on the %s skips: %d notes stacked on a sample, %d steps struck twice, latest onset %.1f samples after its step, tempo within %.3f %%, %u skip",
                  stallMs, (int)std::lround(4.0 / step), link ? "solo Link timeline" : "loop clock", stackedOnSample, twicePerStep, worstLate, tempo * 100.0, r.seq->skips());
    check(stackedOnSample == 0 && twicePerStep == 0 && worstLate <= (double)kFrames + 1.0 && tempo < 0.01 && r.seq->skips() >= 1, what);
}

static std::map<long long, int> arpByStep(ArpDirection direction, bool link, bool stalled) {
    Rig r;
    if (link) onSoloLink(r, 50.0);
    else r.loopBeats = 8.0;
    r.block();
    r.seq->setMode(PlayMode::Repeat);
    r.dial(kArpPage, kArpDirection, choiceCentre((int)direction, kArpDirections));
    r.dial(kArpPage, kArpOctaves, choiceCentre(1, kArpMaxOctaves));
    for (int k : { 64, 60, 67, 71 }) r.seq->keyDown(k, 100);
    const double start = r.beat();
    r.untilBeat(start + 2.9);
    if (stalled) r.stall(3360);
    r.untilBeat(start + 10.0);
    std::map<long long, int> byStep;
    for (auto& h : r.onsets()) byStep[std::llround(h.beat / 0.25)] = h.note;
    return byStep;
}

static void aStallKeepsTheArpOrder() {
    for (bool link : { false, true })
        for (ArpDirection direction : { ArpDirection::Up, ArpDirection::UpDown, ArpDirection::Random }) {
            const std::map<long long, int> steady = arpByStep(direction, link, false);
            const std::map<long long, int> stalled = arpByStep(direction, link, true);
            int shared = 0, differ = 0;
            for (auto& [k, note] : stalled) {
                auto it = steady.find(k);
                if (it == steady.end()) continue;
                shared++;
                differ += it->second != note;
            }
            char what[200];
            std::snprintf(what, sizeof what, "%s arp on the %s plays the same note on each of %d steps after a 70 ms stall as without it (%d differ, %zu skipped)",
                          direction == ArpDirection::Up ? "an up" : direction == ArpDirection::UpDown ? "an up-and-down" : "a random",
                          link ? "solo Link timeline" : "loop clock", shared, differ, steady.size() - stalled.size());
            check(differ == 0 && shared + 3 >= (int)steady.size() && stalled.size() < steady.size(), what);
        }
}

static void fuzz() {
    int stuck = 0, badOffsets = 0;
    for (int seed = 0; seed < 300; seed++) {
        Rig r;
        std::mt19937 rng((unsigned)seed);
        r.drums = { 48, 49, 50 };
        r.loopBeats = (double)(1 << (rng() % 6));
        std::set<int> down;
        for (int b = 0; b < 6000; b++) {
            if (rng() % 20 == 0) {
                const int note = 46 + (int)(rng() % 12);
                if (down.count(note)) { r.seq->keyUp(note); down.erase(note); } else { r.seq->keyDown(note, 1 + (int)(rng() % 127)); down.insert(note); }
            }
            if (rng() % 200 == 0) r.seq->setMode((PlayMode)(rng() % 3));
            if (rng() % 60 == 0) r.seq->moveDial((int)(rng() % kAutomationLanes), (float)(rng() % 128) / 127.0f);
            if (rng() % 900 == 0) r.seq->stop();
            if (rng() % 900 == 0) r.seq->resume();
            if (rng() % 2000 == 0) r.seq->clear();
            if (rng() % 500 == 0) r.bpm = 60 + rng() % 140;
            if (rng() % 700 == 0) r.stall((int)(rng() % 30000));
            if (rng() % 1500 == 0) { r.created = true; r.phase = 0.1; r.loopBeats = (double)(1 << (rng() % 6)); }
            r.block();
        }
        for (int note : down) r.seq->keyUp(note);
        r.seq->clear();
        r.seq->setMode(PlayMode::Free);
        r.block(); r.block();
        for (auto& b : r.balance) stuck += b.second != 0;
        for (size_t i = 1; i < r.heard.size(); i++) badOffsets += r.heard[i].sample < r.heard[i - 1].sample;
        stuck += r.seq->needsRun();
    }
    check(stuck == 0 && badOffsets == 0, "300 random sessions leave no note hanging and keep every block in time order (" + std::to_string(stuck) + " hanging, " + std::to_string(badOffsets) + " out of order)");
}

int main() {
    for (int rate : { 2, 6, 7, 10 }) repeatStaysOnTheGridForThirtyMinutes(rate, false);
    repeatStaysOnTheGridForThirtyMinutes(6, true);
    arpDirections();
    latchHoldsUntilTheNextChord();
    sequenceRepeatsForAHundredPasses();
    quantizedNotesDoNotDouble();
    quantizedNearTheWrapStaysInTheNextPass();
    stopAndClear();
    patternsAreHandedOverAndStored();
    everyDialReachesItsParameter();
    aNewFirstLoopPlaysThePatternAtOnce();
    soloLinkArpLandsOnLinkSixteenths();
    subBlockLinkJitterIsPulledNotSkipped();
    for (bool link : { false, true })
        for (int rate : { 8, 10 })
            for (double ms : { 70.0, 120.0 }) aStallSkipsLikeTheLoops(rate, ms, link);
    aStallKeepsTheArpOrder();
    fuzz();
    std::printf("note-sequencer: %s\n", failures ? "FAIL" : "PASS");
    return failures ? 1 : 0;
}
