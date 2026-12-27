#include "dsp/from_the_top.h"
#include "dsp/mix_controls.h"
#include "dsp/rt_arena.h"
#include "dsp/sample_pool.h"
#include "dsp/source_cut.h"
#include "dsp/surge_synth.h"
#include "control/sound_shelf.h"
#include "dsp/synth_sounds.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <initializer_list>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace aloop::synthpatch;

namespace {

using Audio = std::vector<float>;
constexpr int kRate = 48000;
constexpr int kBlock = 64;
constexpr double kBpm = 130.0;
constexpr double kBeat = kRate * 60.0 / kBpm;
constexpr int kBar = 16;

int faults = 0;

Audio wavOf(const std::string& path) {
    Audio x;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) {
        std::fprintf(stderr, "no %s\n", path.c_str());
        std::exit(2);
    }
    char id[4];
    uint32_t bytes = 0;
    std::fseek(f, 12, SEEK_SET);
    while (std::fread(id, 1, 4, f) == 4 && std::fread(&bytes, 4, 1, f) == 1) {
        if (std::memcmp(id, "data", 4) != 0) {
            std::fseek(f, (long)(bytes + (bytes & 1u)), SEEK_CUR);
            continue;
        }
        std::vector<int16_t> pcm(bytes / 2);
        pcm.resize(std::fread(pcm.data(), 2, pcm.size(), f));
        for (const int16_t v : pcm) x.push_back((float)v / 32768.0f);
        break;
    }
    std::fclose(f);
    return x;
}

float kneed(float v) {
    const float a = std::fabs(v);
    if (a <= 0.7f) return v;
    return std::copysign(0.7f + 0.29f * std::tanh((a - 0.7f) / 0.29f), v);
}

void writeWav(const std::string& path, const Audio& x) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) std::exit(2);
    const uint32_t bytes = (uint32_t)x.size() * 2, rate = kRate, byteRate = kRate * 2, fmt = 16, riff = 36 + bytes;
    const uint16_t one = 1, two = 2, bits = 16;
    std::fwrite("RIFF", 1, 4, f);
    std::fwrite(&riff, 4, 1, f);
    std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmt, 4, 1, f);
    std::fwrite(&one, 2, 1, f);
    std::fwrite(&one, 2, 1, f);
    std::fwrite(&rate, 4, 1, f);
    std::fwrite(&byteRate, 4, 1, f);
    std::fwrite(&two, 2, 1, f);
    std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f);
    std::fwrite(&bytes, 4, 1, f);
    for (const float v : x) {
        const int16_t s = (int16_t)std::lround(kneed(v) * 32767.0f);
        std::fwrite(&s, 2, 1, f);
    }
    std::fclose(f);
}

struct Drums {
    Audio kick, hat;
    explicit Drums(const std::string& kit) : kick(wavOf(kit + "/00-kick.wav")), hat(wavOf(kit + "/10-hat-open.wav")) {}

    static void strike(Audio& into, const Audio& hit, double sixteenth, float level) {
        const size_t at = (size_t)(sixteenth * kBeat / 4.0);
        for (size_t i = 0; i < hit.size() && at + i < into.size(); i++) into[at + i] += level * hit[i];
    }
    void play(Audio& into, int sixteenths, float level) const {
        for (int s = 0; s < sixteenths; s++) {
            if (s % 4 == 0) strike(into, kick, s, level);
            if (s % 4 == 2) strike(into, hat, s, 0.35f * level);
        }
    }
};

struct Strike {
    int sixteenth;
    int length;
    std::vector<int> notes;
    int velocity;
};
using Phrase = std::vector<Strike>;

struct Instrument {
    aloop::SurgeSynth synth;
    Instrument() {
        synth.setRandomSeed(1);
        if (!synth.init((float)kRate, 8)) {
            std::fprintf(stderr, "the synth did not start\n");
            std::exit(1);
        }
        synth.setInlineProbe(false);
        synth.setWaitForWorker(true);
        synth.setTempo((float)kBpm);
        synth.setEngaged(true);
    }

    Audio play(const Phrase& phrase, int phraseSixteenths, int sixteenths, int tail, const std::function<void(double)>& turn) {
        const double step = kBeat / 4.0;
        const size_t blocks = (size_t)((double)(sixteenths + tail) * step / kBlock);
        Audio out(blocks * kBlock);
        int next = 0;
        std::vector<std::pair<double, int>> ends;
        for (size_t b = 0; b < blocks; b++) {
            const double now = (double)(b * kBlock) / step;
            turn(std::min(1.0, now / (double)sixteenths));
            for (size_t e = 0; e < ends.size();) {
                if (ends[e].first > now) {
                    e++;
                    continue;
                }
                synth.noteOff(ends[e].second);
                ends.erase(ends.begin() + (long)e);
            }
            while (next < sixteenths && (double)next <= now) {
                for (const Strike& s : phrase) {
                    if (s.sixteenth != next % phraseSixteenths) continue;
                    for (const int note : s.notes) {
                        synth.noteOn(note, s.velocity);
                        ends.push_back({ (double)(next + s.length) - 0.15, note });
                    }
                }
                next++;
            }
            synth.render(&out[b * kBlock], kBlock);
        }
        synth.allNotesOff();
        Audio rest(kBlock);
        for (int b = 0; b < kRate / kBlock; b++) synth.render(rest.data(), kBlock);
        return out;
    }
};

struct Recording {
    std::string file, title, about;
    Audio sound;
    struct Mark { double seconds; std::string text; };
    std::vector<Mark> marks;

    void add(const std::string& text, const Audio& part) {
        double sum = 0.0, peak = 0.0;
        for (const float v : part) {
            sum += (double)v * v;
            peak = std::max(peak, (double)std::fabs(v));
        }
        const double rms = std::sqrt(sum / (double)part.size());
        const bool ok = std::isfinite(sum) && rms > 1.0e-3 && peak < 4.0;
        if (!ok) faults++;
        std::printf("%s\t%s\t%s\tpeak %.1f dBFS\tRMS %.1f dBFS\n", ok ? "ok" : "FAIL", file.c_str(), text.c_str(), 20.0 * std::log10(peak + 1.0e-9), 20.0 * std::log10(rms + 1.0e-9));
        marks.push_back({ (double)sound.size() / kRate, text });
        sound.insert(sound.end(), part.begin(), part.end());
        sound.insert(sound.end(), (size_t)(kRate / 4), 0.0f);
    }
};

std::string kindOf(const aloop::SurgeSynth& synth) {
    static const char* const kinds[aloop::kShelfKinds] = { "BASS", "LEAD", "STAB", "PAD" };
    const int index = synth.sound();
    if (index < aloop::synthpatch::kCanonicalSoundCount) return kinds[index % aloop::kSoundsInAFamily / aloop::kShelfPlacesInAKind];
    const std::string family = synth.familyName();
    if (family == "BASS" || family == "SQUELCH") return "BASS";
    if (family == "LEADS" || family == "MODAL") return "LEAD";
    if (family == "STABS" || family == "PERC") return "STAB";
    return "PAD";
}

Phrase phraseFor(const aloop::SurgeSynth& synth, int& sixteenths) {
    const std::string kind = kindOf(synth);
    const bool low = synth.patchDial(Octave) < 0.4f;
    const int up = synth.patchDial(Octave) > 0.6f ? -12 : 0;
    const bool chordByItself = zoneOf(synth.patchDial(Engine), kEngines) == start::Chord;
    sixteenths = 2 * kBar;
    Phrase p;
    if (kind == "BASS") {
        const int root = low ? 45 : 33;
        const int line[8] = { 0, 0, 12, 0, 0, 3, 0, -2 };
        for (int s = 0; s < 2 * kBar; s++)
            if (s % 4 != 0) p.push_back({ s, 1, { root + line[(s / 2) % 8] }, s % 4 == 2 ? 115 : 85 });
    } else if (kind == "LEAD") {
        const int line[] = { 69, 72, 76, 74, 72, 67, 69 };
        const int at[] = { 0, 3, 6, 10, 14, 19, 22 };
        const int length[] = { 3, 3, 4, 4, 5, 3, 8 };
        for (int k = 0; k < 7; k++) p.push_back({ at[k], length[k], { line[k] + up }, k % 2 ? 90 : 110 });
    } else if (kind == "STAB") {
        for (const int s : { 2, 10, 13, 18, 26 }) p.push_back({ s, 1, chordByItself ? std::vector<int>{ s < 16 ? 57 : 55 } : s < 16 ? std::vector<int>{ 57, 60, 64 } : std::vector<int>{ 55, 58, 62 }, s % 8 == 2 ? 112 : 88 });
    } else {
        sixteenths = 4 * kBar;
        p.push_back({ 0, 2 * kBar, { 45 + up, 57 + up, 60 + up, 64 + up }, 95 });
        p.push_back({ 2 * kBar, 2 * kBar, { 41 + up, 57 + up, 60 + up, 65 + up }, 95 });
    }
    return p;
}

void overlay(Audio& onto, const Audio& what, float level) {
    for (size_t i = 0; i < onto.size() && i < what.size(); i++) onto[i] += level * what[i];
}

Audio oneSound(Instrument& instrument, const Drums& drums, const std::function<void(double)>& turn, int repeats) {
    int sixteenths = 0;
    const Phrase phrase = phraseFor(instrument.synth, sixteenths);
    const int whole = sixteenths * repeats;
    const bool pad = kindOf(instrument.synth) == "PAD";
    Audio out = instrument.play(phrase, sixteenths, whole, pad ? kBar : 6, turn);
    for (float& v : out) v *= 0.8f;
    if (!pad) {
        Audio beat(out.size());
        drums.play(beat, whole, 0.4f);
        overlay(out, beat, 1.0f);
    }
    return out;
}

struct Turned {
    const char* what;
    const char* sound;
    int dial;
    float from, to;
    std::initializer_list<int> alsoOn;
    int alsoDial;
    float alsoAt;
};

void recallNamed(aloop::SurgeSynth& synth, const char* name) {
    for (int k = 0; k < aloop::SurgeSynth::soundCount(); k++) {
        synth.recallSound(k);
        if (std::string(synth.soundName()) == name) return;
    }
    std::fprintf(stderr, "no sound %s\n", name);
    std::exit(2);
}

void addTurned(Recording& r, Instrument& instrument, const Drums& drums, const Turned& t) {
    recallNamed(instrument.synth, t.sound);
    for (const int on : t.alsoOn) instrument.synth.setPatchDial(on, 1.0f);
    if (t.alsoDial >= 0) instrument.synth.setPatchDial(t.alsoDial, t.alsoAt);
    char first[32], last[32];
    instrument.synth.setPatchDial(t.dial, t.from);
    instrument.synth.patchDialText(t.dial, first, sizeof first);
    instrument.synth.setPatchDial(t.dial, t.to);
    instrument.synth.patchDialText(t.dial, last, sizeof last);
    const Audio part = oneSound(instrument, drums, [&](double u) {
        const double turned = std::max(0.0, std::min(1.0, (u - 0.2) / 0.6));
        instrument.synth.setPatchDial(t.dial, t.from + (t.to - t.from) * (float)turned);
    }, 3);
    r.add(std::string(t.what) + " (" + t.sound + ", " + first + " to " + last + ")", part);
}

struct Held {
    const char* what;
    double fromBar, toBar;
    std::function<void(aloop::MixDials&, double)> down;
    std::function<void(aloop::MixDials&)> always;
};

void addHeld(Recording& r, const Audio& bed, const Audio& live, const Held& h) {
    const size_t blocks = (size_t)(6.0 * 4.0 * kBeat / kBlock);
    auto swirl = std::make_unique<aloop::Swirl>();
    auto space = std::make_unique<aloop::DubSpace>();
    auto punch = std::make_unique<aloop::MixPunch>();
    swirl->init(kRate, kBlock);
    space->init(kRate, kBlock);
    punch->init(kRate, kBlock);
    aloop::SourceCut sourceCut;
    sourceCut.init(kRate, kBlock);
    Audio out(blocks * kBlock);
    for (size_t b = 0; b < blocks; b++) {
        const double bar = (double)(b * kBlock) / (4.0 * kBeat);
        aloop::MixDials d;
        if (h.always) h.always(d);
        if (bar >= h.fromBar && bar < h.toBar) h.down(d, (bar - h.fromBar) / (h.toBar - h.fromBar));
        float hand[kBlock], loops[kBlock], harmony[kBlock] = {}, wet[kBlock];
        for (int i = 0; i < kBlock; i++) {
            hand[i] = live[(b * kBlock + (size_t)i) % live.size()];
            loops[i] = bed[(b * kBlock + (size_t)i) % bed.size()];
        }
        swirl->process(d.swirl, d.modRate, kBeat, hand, kBlock);
        sourceCut.cutBeforeTheSends(d.cut > 0.5f, hand, loops, harmony, kBlock);
        space->process(hand, wet, kBlock, d.space);
        for (int i = 0; i < kBlock; i++) out[b * kBlock + (size_t)i] = wet[i] + loops[i];
        punch->process(&out[b * kBlock], kBlock, d.punch, kBeat);
    }
    r.add(h.what, out);
}

Audio loopOf(Instrument& instrument, const char* sound) {
    recallNamed(instrument.synth, sound);
    int sixteenths = 0;
    const Phrase phrase = phraseFor(instrument.synth, sixteenths);
    Audio x = instrument.play(phrase, sixteenths, sixteenths, 0, [](double) {});
    x.resize((size_t)(sixteenths * kBeat / 4.0));
    return x;
}

struct LoopSession {
    static constexpr long kBeatSamples = 346 * kBlock;
    static constexpr long kBarSamples = 4 * kBeatSamples;

    struct Zones {
        std::map<std::string, float*> at;
        std::string box;
        void openVerticalBox(const char* l) { box = l; }
        void closeBox() {}
        void put(const char* l, float* z) { at[box + "/" + l] = z; }
        void addButton(const char* l, float* z) { put(l, z); }
        void addCheckButton(const char* l, float* z) { put(l, z); }
        void addHorizontalSlider(const char* l, float* z, float, float, float, float) { put(l, z); }
        void addHorizontalBargraph(const char* l, float* z, float, float) { put(l, z); }
    };

    std::unique_ptr<aloop::LoopEngine> engine = std::make_unique<aloop::LoopEngine>(&aloop::samplePool());
    Zones zones;
    aloop::FromTheTop top;
    float presses = 0.0f;
    double barLength = 0.0, phase = 0.0;
    bool jumped = false;

    LoopSession() { engine->buildUserInterface(&zones); }

    float& zone(int looper, const char* what) {
        char name[48];
        std::snprintf(name, sizeof name, "looper%2d/%s", looper, what);
        return *zones.at.at(name);
    }

    Audio run(long samples, const Audio* played = nullptr, size_t from = 0) {
        Audio out((size_t)samples);
        for (size_t at = 0; at < out.size(); at += kBlock) {
            float in[kBlock] = {};
            if (played) for (size_t i = 0; i < kBlock; i++) in[i] = (*played)[(from + at + i) % played->size()];
            double phases[kBlock] = {};
            top.hear(presses);
            if (barLength > 0.0) {
                if (top.beatIsInThisBlock({ phase, 1.0, (double)kBeatSamples, barLength, kBlock }, false)) {
                    engine->startEveryLoopAtTheTop(top.top());
                    phase = top.top().phaseNow;
                    jumped = true;
                }
                for (int i = 0; i < kBlock; i++) phases[i] = std::fmod(phase + i, barLength);
                phase = std::fmod(phase + kBlock, barLength);
            }
            const aloop::LoopEngine::Inputs inputs{ in, phases, 0.0f, 1.0f, 1.0f, (float)barLength, 0.0f, 4.0f, 0.0f };
            engine->compute(kBlock, inputs, &out[at], nullptr);
        }
        return out;
    }

    void take(int looper, const Audio& played, long samples) {
        zone(looper, "rec") = 1.0f;
        run(kBlock, &played, 0);
        zone(looper, "finishtarget") = (float)samples;
        run(samples - kBlock, &played, kBlock);
        zone(looper, "rec") = 0.0f;
        zone(looper, "finishreq") = 1.0f;
        run(kBlock, &played, 0);
        if (barLength <= 0.0) barLength = (double)samples;
        zone(looper, "finishreq") = 0.0f;
        zone(looper, "play") = 1.0f;
    }
};

void addFromTheTop(Recording& r, const Audio& beat, const Audio& bass, const Audio& chord) {
    LoopSession s;
    s.run(16 * kBlock);
    s.take(0, beat, LoopSession::kBarSamples);
    s.run(3 * LoopSession::kBeatSamples - kBlock);
    s.take(1, bass, 2 * LoopSession::kBarSamples);
    s.run(2 * LoopSession::kBeatSamples + LoopSession::kBeatSamples / 2 - 7 * kBlock);
    s.take(2, chord, 2 * LoopSession::kBarSamples);
    while (s.phase != 0.0) s.run(kBlock);
    Audio out = s.run(4 * LoopSession::kBarSamples + 2 * LoopSession::kBeatSamples + LoopSession::kBeatSamples / 2 - 5 * kBlock);
    const double pressedAt = (double)out.size() / kRate;
    s.presses = 1.0f;
    const Audio after = s.run(4 * LoopSession::kBarSamples);
    if (!s.jumped) faults++;
    out.insert(out.end(), after.begin(), after.end());
    const double began = (double)r.sound.size() / kRate;
    r.add("FROM THE TOP: bass and chord hang beside the beat, one press at 0:" + std::to_string((int)(began + pressedAt)) + " puts all three at their beginning", out);
}

void writeIndex(const std::string& dir, const std::vector<Recording>& all) {
    FILE* f = std::fopen((dir + "/index.html").c_str(), "wb");
    if (!f) std::exit(2);
    std::fprintf(f, "<!doctype html><html lang=\"en\"><meta charset=\"utf-8\"><meta name=\"viewport\" content=\"width=device-width,initial-scale=1\"><title>MC-420 by ear</title>"
                    "<style>body{font:16px/1.5 system-ui;max-width:44rem;margin:2rem auto;padding:0 1rem;background:#111;color:#eee}audio{width:100%%}button{font:inherit;margin:.2rem;padding:.4rem .7rem;border:1px solid #555;border-radius:.4rem;background:#222;color:#eee}</style>"
                    "<h1>MC-420 by ear</h1><p>Press a name to hear it.</p>");
    for (const Recording& r : all) {
        std::fprintf(f, "<section><h2>%s</h2><p>%s</p><audio controls preload=\"none\" src=\"%s.mp3\"></audio><div>", r.title.c_str(), r.about.c_str(), r.file.c_str());
        for (const Recording::Mark& m : r.marks) std::fprintf(f, "<button data-at=\"%.2f\">%s</button>", m.seconds, m.text.c_str());
        std::fprintf(f, "</div></section>");
    }
    std::fprintf(f, "<script>document.querySelectorAll('button').forEach(b=>b.onclick=()=>{const a=b.closest('section').querySelector('audio');document.querySelectorAll('audio').forEach(o=>o!==a&&o.pause());"
                    "const go=()=>{a.currentTime=+b.dataset.at;a.play()};if(a.readyState)go();else{a.addEventListener('loadedmetadata',go,{once:true});a.load()}})</script></html>");
    std::fclose(f);
}

}

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: synth_audition <factory kit directory> <output directory>\n");
        return 2;
    }
    aloop::rtarena::init((size_t)16 << 20);
    const Drums drums(argv[1]);
    const std::string dir = argv[2];
    auto instrument = std::make_unique<Instrument>();
    std::vector<Recording> all;

    for (const std::string kind : { "BASS", "LEAD", "STAB", "PAD" }) {
        Recording r;
        r.file = "sounds-" + kind;
        r.title = "Start sounds: " + kind;
        r.about = "Each sound as it comes, dials untouched.";
        for (int k = 0; k < aloop::SurgeSynth::soundCount(); k++) {
            instrument->synth.recallSound(k);
            if (kindOf(instrument->synth) != kind) continue;
            const std::string name = instrument->synth.soundName();
            r.add(name, oneSound(*instrument, drums, [](double) {}, 1));
        }
        all.push_back(std::move(r));
    }

    const std::string turnedAbout = "One dial turned from one end to the other, everything else left alone.";
    struct Group { const char* file; const char* title; std::vector<Turned> turned; };
    const std::vector<Group> groups = {
        { "patch-sound", "Patching: the sound", {
            { "WIDTH", "UNISON LED", Width, 0.0f, 1.0f, {}, -1, 0 }, { "BITE", "SYNC LEAD", Bite, 0.0f, 1.0f, {}, -1, 0 },
            { "SUB", "ACID PLUCK", SubNoise, 0.5f, 0.0f, {}, -1, 0 }, { "NOISE", "DARK CHORD", SubNoise, 0.5f, 1.0f, {}, -1, 0 },
            { "INTERVAL", "UNISON LED", Interval, 0.5f, 1.0f, {}, -1, 0 }, { "SHAPE", "ROUND", Shape, 0.0f, 1.0f, {}, -1, 0 },
            { "ENGINE", "SLIDE LEAD", Engine, 0.0f, 0.68f, {}, -1, 0 } } },
        { "patch-movement", "Patching: movement", {
            { "MOTION", "PSY BASS", Motion, 0.0f, 1.0f, {}, -1, 0 }, { "SPEED", "TWO FLOORS", MotionSpeed, 0.35f, 0.95f, {}, -1, 0 },
            { "MOTION to pitch", "SIREN", Motion, 0.0f, 0.8f, { ToPitch }, -1, 0 }, { "GLIDE", "HOLLOW", Glide, 0.5f, 0.85f, {}, -1, 0 },
            { "PITCH ENVELOPE", "CHIRP", PitchEnvelope, 0.5f, 1.0f, {}, -1, 0 } } },
        { "patch-filter", "Patching: filter and length", {
            { "CUTOFF", "ACID PLUCK", Cutoff, 0.15f, 0.8f, {}, -1, 0 }, { "RESONANCE", "ACID GLTCH", Resonance, 0.0f, 1.0f, {}, -1, 0 },
            { "FILTER", "DARK CHORD", FilterType, 0.0f, 1.0f, {}, -1, 0 }, { "ENVELOPE", "SH101 BASS", Envelope, 0.5f, 1.0f, {}, -1, 0 },
            { "DRIVE", "SH101 BASS", Drive, 0.0f, 1.0f, {}, -1, 0 }, { "LENGTH", "PLUCK", Length, 0.0f, 1.0f, {}, -1, 0 } } },
        { "patch-space", "Patching: reverb and delay", {
            { "REVERB", "PLUCK", Reverb, 0.0f, 1.0f, {}, -1, 0 }, { "DELAY", "CHIRP", Delay, 0.0f, 1.0f, {}, -1, 0 },
            { "DELAY TIME", "DARK CHORD", DelayTime, 0.1f, 0.95f, {}, Delay, 0.6f } } },
    };
    for (const Group& g : groups) {
        Recording r;
        r.file = g.file;
        r.title = g.title;
        r.about = turnedAbout;
        for (const Turned& t : g.turned) addTurned(r, *instrument, drums, t);
        all.push_back(std::move(r));
    }

    Audio bed((size_t)(8.0 * kBeat));
    drums.play(bed, 2 * kBar, 0.4f);
    overlay(bed, loopOf(*instrument, "SH101 BASS"), 0.6f);
    Audio live = loopOf(*instrument, "DARK CHORD");
    for (float& v : live) v *= 0.7f;

    Recording whole;
    whole.file = "mix-whole";
    whole.title = "The whole mix";
    whole.about = "Two bars as it is, then the function, then let go.";
    using Dials = aloop::MixDials;
    for (const Held& h : std::initializer_list<Held>{
             { "ALL FILTER back", 2, 4, [](Dials& d, double u) { d.punch.filter = 0.5f - 0.5f * (float)u; }, nullptr },
             { "ALL FILTER forward", 2, 4, [](Dials& d, double u) { d.punch.filter = 0.5f + 0.5f * (float)u; }, nullptr },
             { "LOW CUT", 2, 4, [](Dials& d, double) { d.punch.lowCut = 1.0f; }, nullptr },
             { "SWEEP", 3, 4, [](Dials& d, double) { d.punch.sweep = 1.0f; }, nullptr },
             { "TAPE STOP", 3.5, 4, [](Dials& d, double) { d.punch.tapeStop = 1.0f; }, nullptr } })
        addHeld(whole, bed, live, h);
    all.push_back(std::move(whole));

    Recording moments;
    moments.file = "mix-cut-and-top";
    moments.title = "Cut and from the top";
    moments.about = "Cut: held for a beat, then for half a bar; the echo rings on alone and everything comes back in time.";
    addHeld(moments, bed, live, { "CUT", 2.75, 4, [](Dials& d, double u) { d.cut = u < 0.2 || u >= 0.6 ? 1.0f : 0.0f; },
                                 [](Dials& d) { d.space.delay = 0.6f; d.space.time = (float)(0.75 * kBeat / kRate); } });
    Audio beat((size_t)(4.0 * kBeat)), bass = loopOf(*instrument, "SH101 BASS");
    drums.play(beat, kBar, 0.4f);
    for (float& v : bass) v *= 0.6f;
    addFromTheTop(moments, beat, bass, live);
    all.push_back(std::move(moments));

    Recording hand;
    hand.file = "mix-in-hand";
    hand.title = "The sound in hand";
    hand.about = "The chord goes through the function, drums and bass stay as they are.";
    const auto echoing = [](Dials& d) { d.space.delay = 0.6f; d.space.time = (float)(0.75 * kBeat / kRate); };
    const auto roomy = [](Dials& d) { d.space.reverb = 0.8f; };
    for (const Held& h : std::initializer_list<Held>{
             { "PHASER", 2, 5, [](Dials& d, double u) { d.swirl = 0.5f - 0.5f * (float)std::min(1.0, 2.0 * u); }, nullptr },
             { "FLANGER", 2, 5, [](Dials& d, double u) { d.swirl = 0.5f + 0.5f * (float)std::min(1.0, 2.0 * u); }, nullptr },
             { "THROW to the delay", 2, 2.25, [](Dials& d, double) { d.space.throwDelay = 1.0f; d.space.throwTail = 0.6f; }, [](Dials& d) { d.space.time = (float)(0.75 * kBeat / kRate); } },
             { "THROW to the reverb", 2, 2.25, [](Dials& d, double) { d.space.throwReverb = 1.0f; d.space.throwTail = 0.8f; }, nullptr },
             { "FREEZE", 2.25, 4, [](Dials& d, double) { d.space.freeze = 1.0f; }, echoing },
             { "TAIL long", 2, 6, [](Dials& d, double) { d.space.tail = 1.0f; }, roomy },
             { "TAIL short", 2, 6, [](Dials& d, double) { d.space.tail = 0.0f; }, roomy },
             { "FEEDBACK up to 110 percent", 2, 4, [](Dials& d, double u) { d.space.feedback = 0.5f + 0.5f * (float)u; }, echoing },
             { "TONE dark", 2, 6, [](Dials& d, double u) { d.space.tone = 0.5f - 0.5f * (float)u; }, echoing },
             { "TONE bright", 2, 6, [](Dials& d, double u) { d.space.tone = 0.5f + 0.5f * (float)u; }, echoing },
             { "WARBLE", 2, 6, [](Dials& d, double u) { d.space.warble = (float)u; }, echoing } })
        addHeld(hand, bed, live, h);
    all.push_back(std::move(hand));

    for (const Recording& r : all) writeWav(dir + "/" + r.file + ".wav", r.sound);
    writeIndex(dir, all);
    std::printf("synth-audition: %s\n", faults ? "FAIL" : "PASS");
    return faults ? 1 : 0;
}
