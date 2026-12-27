#include "dsp/rt_arena.h"
#include "dsp/surge_synth.h"
#include "dsp/synth_sounds.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <dlfcn.h>

using namespace aloop::synthpatch;

extern "C" int dladdr(const void* address, Dl_info* found) noexcept {
    static char program[] = "/proc/self/exe";
    *found = Dl_info{};
    found->dli_fname = program;
    found->dli_fbase = const_cast<void*>(address);
    return 1;
}

namespace {
constexpr int kRate = 48000, kBlock = 32, kVoices = 8;
using Audio = std::vector<float>;

struct Note { double at, length; int key, strength; };
struct Turn { int dial; double from, to; float start, end; };
struct Hit { double at; std::string file; float level; };
struct Figure { std::vector<Note> notes; std::vector<Turn> turns; std::vector<Hit> hits; double beats = 0.0; };
struct Play { std::string patch, figure, file; double tempo; };

int lineNumber = 0;
std::string textFile;
[[noreturn]] void stop(const std::string& why) {
    std::fprintf(stderr, "%s:%d: %s\n", textFile.c_str(), lineNumber, why.c_str());
    std::exit(2);
}

std::string plain(std::string s) {
    for (char& c : s) c = c == ' ' ? '_' : (char)std::tolower((unsigned char)c);
    return s;
}

int dialNamed(const std::string& name) {
    for (int n = 0; n < kDials; n++) if (Patch::has(n) && plain(Patch::dialName(n)) == plain(name)) return n;
    stop("no dial " + name + "; patch_bench --dials lists them");
}

const std::map<std::string, float>& wordsOf(int dial) {
    using namespace start;
    static const std::map<std::string, float> engines = { { "waves", engine(Waves).v }, { "fold", engine(Fold).v }, { "fm", engine(Fm).v }, { "formant", engine(Formant).v }, { "harmonic", engine(Harmonic).v },
        { "wavetable", engine(Wavetable).v }, { "chord", engine(Chord).v }, { "speech", engine(Speech).v }, { "swarm", engine(Swarm).v }, { "noise", engine(Noise).v }, { "particle", engine(Particle).v } };
    static const std::map<std::string, float> filters = { { "ladder", filter(Ladder).v }, { "ob24", filter(Ob24).v }, { "diode", filter(Diode).v }, { "k35low", filter(K35Low).v }, { "band", filter(Band).v },
        { "k35high", filter(K35High).v }, { "notch", filter(Notch).v }, { "comb", filter(Comb).v } };
    static const std::map<std::string, float> speeds = [] {
        std::map<std::string, float> m;
        for (int k = 0; k < kMotionStepCount; k++) m[plain(kMotionSteps[k].name)] = inZone(k, kMotionStepCount);
        return m;
    }();
    static const std::map<std::string, float> delays = [] {
        std::map<std::string, float> m;
        for (int k = 0; k < kDelayStepCount; k++) m[plain(kDelaySteps[k].name)] = inZone(k, kDelayStepCount);
        return m;
    }();
    static const std::map<std::string, float> none;
    return dial == Engine ? engines : dial == FilterType ? filters : dial == MotionSpeed ? speeds : dial == DelayTime ? delays : none;
}

float placeOf(int dial, const std::string& text) {
    const auto& words = wordsOf(dial);
    if (const auto word = words.find(plain(text)); word != words.end()) return word->second;
    char* end = nullptr;
    const float x = std::strtof(text.c_str(), &end);
    const std::string unit = plain(end);
    if (end == text.c_str()) stop("no value " + text + " for " + Patch::dialName(dial));
    if (unit.empty()) {
        if (x < 0.0f || x > 1.0f) stop("a place lies between 0 and 1: " + text);
        return x;
    }
    if (unit == "hz" && dial == Cutoff) return start::hz(x).v;
    if (unit == "ms" && (dial == Attack || dial == FilterAttack)) return placeBetween(kAttackLow, kAttackHigh, x / 1000.0f);
    if (unit == "ms" && (dial == Decay || dial == Release || dial == FilterDecay || dial == FilterRelease)) return placeBetween(kFallLow, kFallHigh, x / 1000.0f);
    if (unit == "st" && (dial == Interval || dial == Pitch)) return dial == Interval ? start::interval((int)x).v : atSemitones((int)x);
    if (unit == "oct" && dial == Octave) return start::octave((int)x).v;
    if (unit == "db" && dial == Level) return start::loudness(x).v;
    stop("the unit in " + text + " does not belong to " + Patch::dialName(dial));
}

struct Book {
    std::map<std::string, std::vector<Placed>> patches;
    std::map<std::string, Figure> figures;
    std::vector<Play> plays;
    std::string kit;
};

Book read(const std::string& path) {
    Book book;
    std::ifstream in(path);
    if (!in) stop("cannot be read");
    double tempo = 130.0;
    std::string line, patch, figure;
    while (std::getline(in, line)) {
        lineNumber++;
        std::istringstream words(line);
        std::string first;
        if (!(words >> first)) continue;
        const auto next = [&](auto& into) { if (!(words >> into)) stop("something is missing after " + first); };
        if (first == "tempo") next(tempo);
        else if (first == "kit") next(book.kit);
        else if (first == "patch") {
            next(patch);
            figure.clear();
            book.patches[patch];
        } else if (first == "figure") {
            next(figure);
            patch.clear();
            book.figures[figure];
        } else if (first == "play") {
            Play p{ "", "", "", tempo };
            next(p.patch);
            next(p.figure);
            if (!(words >> p.file)) p.file = p.patch + "-" + p.figure;
            if (!book.patches.count(p.patch)) stop("no patch " + p.patch);
            if (!book.figures.count(p.figure)) stop("no figure " + p.figure);
            if (p.file.find('/') != std::string::npos) stop("a file name has no /: " + p.file);
            book.plays.push_back(p);
        } else if (!figure.empty()) {
            Figure& f = book.figures[figure];
            if (first == "note") {
                Note n{};
                next(n.at); next(n.length); next(n.key); next(n.strength);
                if (n.key < 0 || n.key > 127 || n.strength < 1 || n.strength > 127 || n.length <= 0.0 || n.at < 0.0) stop("a note is: note <beat> <beats long> <key 0-127> <strength 1-127>");
                f.notes.push_back(n);
                f.beats = std::max(f.beats, n.at + n.length);
            } else if (first == "turn") {
                std::string dial, from, to;
                Turn t{};
                next(dial); next(t.from); next(t.to); next(from); next(to);
                t.dial = dialNamed(dial);
                t.start = placeOf(t.dial, from);
                t.end = placeOf(t.dial, to);
                if (t.to <= t.from) stop("a turn ends after it begins");
                f.turns.push_back(t);
                f.beats = std::max(f.beats, t.to);
            } else if (first == "hit") {
                Hit h{};
                next(h.at); next(h.file); next(h.level);
                f.hits.push_back(h);
                f.beats = std::max(f.beats, h.at + 1.0);
            } else if (first == "beats") next(f.beats);
            else stop("a figure has note, turn, hit and beats, not " + first);
        } else if (!patch.empty()) {
            std::string value;
            next(value);
            const int dial = dialNamed(first);
            auto& placed = book.patches[patch];
            if ((int)placed.size() == kMostPlaced) stop("a patch places at most " + std::to_string(kMostPlaced) + " dials");
            placed.push_back({ dial, placeOf(dial, value) });
        } else stop("no " + first + " here");
    }
    return book;
}

[[noreturn]] void unfit(const std::string& path, const std::string& why) {
    std::fprintf(stderr, "%s: %s; a hit is a WAV with 1 channel, 16 bit, 48000 Hz\n", path.c_str(), why.c_str());
    std::exit(2);
}

Audio wavOf(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) stop("no " + path);
    const std::string all((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    Audio x;
    if (all.size() < 12 || all.compare(0, 4, "RIFF") != 0 || all.compare(8, 4, "WAVE") != 0) unfit(path, "it is no WAV file");
    bool formatRead = false;
    for (size_t at = 12; at + 8 <= all.size();) {
        uint32_t bytes = 0;
        std::memcpy(&bytes, &all[at + 4], 4);
        if (all.compare(at, 4, "fmt ") == 0 && bytes >= 16 && at + 24 <= all.size()) {
            uint16_t kind = 0, channels = 0, bits = 0;
            uint32_t rate = 0;
            std::memcpy(&kind, &all[at + 8], 2);
            std::memcpy(&channels, &all[at + 10], 2);
            std::memcpy(&rate, &all[at + 12], 4);
            std::memcpy(&bits, &all[at + 22], 2);
            const bool wholeNumbers = kind == 1 || kind == 0xfffe;
            if (!wholeNumbers || channels != 1 || rate != (uint32_t)kRate || bits != 16)
                unfit(path, "it has " + std::to_string(channels) + " channel(s), " + std::to_string(bits) + " bit" + (wholeNumbers ? "" : " (not whole numbers)") + ", " + std::to_string(rate) + " Hz");
            formatRead = true;
        }
        if (all.compare(at, 4, "data") == 0) {
            if (!formatRead) unfit(path, "its format is missing");
            for (size_t i = at + 8; i + 2 <= std::min(all.size(), at + 8 + bytes); i += 2) {
                int16_t v = 0;
                std::memcpy(&v, &all[i], 2);
                x.push_back((float)v / 32768.0f);
            }
            break;
        }
        at += 8 + (size_t)bytes + (bytes & 1u);
    }
    if (x.empty()) unfit(path, "it holds no sound");
    return x;
}

int write24(const std::string& path, const Audio& x) {
    std::ofstream out(path, std::ios::binary);
    if (!out) stop("cannot write " + path);
    const auto put = [&](uint32_t v, int bytes) { for (int b = 0; b < bytes; b++) out.put((char)(v >> (8 * b) & 255u)); };
    const uint32_t bytes = (uint32_t)x.size() * 3;
    out << "RIFF";
    put(36 + bytes, 4);
    out << "WAVEfmt ";
    put(16, 4); put(1, 2); put(1, 2); put(kRate, 4); put(kRate * 3, 4); put(3, 2); put(24, 2);
    out << "data";
    put(bytes, 4);
    int clipped = 0;
    for (const float v : x) {
        clipped += std::fabs(v) > 1.0f;
        put((uint32_t)(int32_t)std::lround(std::clamp((double)v, -1.0, 1.0) * 8388607.0), 3);
    }
    return clipped;
}

struct Bench {
    aloop::SurgeSynth synth;
    Bench() {
        synth.setRandomSeed(1);
        synth.keepEveryVoice();
        if (!synth.init((float)kRate, kVoices)) {
            std::fprintf(stderr, "the synth did not start\n");
            std::exit(1);
        }
        synth.setInlineProbe(false);
        synth.setWaitForWorker(true);
        synth.keepEveryVoice();
        synth.setEngaged(true);
    }

    static float peakOf(const float* x, int n) {
        float peak = 0.0f;
        for (int i = 0; i < n; i++) peak = std::max(peak, std::fabs(x[i]));
        return peak;
    }

    void ringOut(Audio* into, double mostSeconds) {
        int quiet = 0;
        for (int b = 0; b < (int)(mostSeconds * kRate / kBlock) && quiet < kRate / kBlock / 4; b++) {
            float x[kBlock] = {};
            synth.render(x, kBlock);
            quiet = peakOf(x, kBlock) < 1.0e-4f ? quiet + 1 : 0;
            if (into) into->insert(into->end(), x, x + kBlock);
        }
    }

    Audio play(const Sound& sound, const Figure& figure, double tempo, const std::string& kit) {
        synth.allNotesOff();
        ringOut(nullptr, 20.0);
        synth.setTempo((float)tempo);
        synth.recallPatch(Patch::stateOf(sound));
        ringOut(nullptr, 1.0);
        const double perBeat = kRate * 60.0 / tempo;
        struct Event { long at; bool on; int key, strength; };
        std::vector<Event> events;
        for (const Note& n : figure.notes) {
            events.push_back({ std::lround(n.at * perBeat), true, n.key, n.strength });
            events.push_back({ std::lround((n.at + n.length) * perBeat) - 1, false, n.key, 0 });
        }
        std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.at < b.at; });
        Audio out;
        size_t next = 0;
        const long end = (long)(figure.beats * perBeat);
        for (long at = 0; at < end; at += kBlock) {
            for (const Turn& t : figure.turns) {
                const double beat = (double)at / perBeat;
                if (beat < t.from - kBlock / perBeat || beat > t.to + kBlock / perBeat) continue;
                synth.setPatchDial(t.dial, t.start + (t.end - t.start) * (float)std::clamp((beat - t.from) / (t.to - t.from), 0.0, 1.0));
            }
            for (; next < events.size() && events[next].at < at + kBlock; next++) {
                if (events[next].on) synth.noteOn(events[next].key, events[next].strength);
                else synth.noteOff(events[next].key);
            }
            float x[kBlock] = {};
            synth.render(x, kBlock);
            out.insert(out.end(), x, x + kBlock);
        }
        for (; next < events.size(); next++) if (!events[next].on) synth.noteOff(events[next].key);
        ringOut(&out, 12.0);
        for (const Hit& h : figure.hits) {
            const Audio hit = wavOf((kit.empty() ? std::string() : kit + "/") + h.file);
            const size_t from = (size_t)(h.at * perBeat);
            for (size_t i = 0; i < hit.size() && from + i < out.size(); i++) out[from + i] += h.level * hit[i];
        }
        return out;
    }

    void call(const Sound& sound) {
        synth.allNotesOff();
        synth.setPatchDial(Release, 0.0f);
        ringOut(nullptr, 3.0);
        synth.recallPatch(Patch::stateOf(sound));
        ringOut(nullptr, 1.0);
    }

    Audio clip(const std::vector<Note>& notes, double seconds) {
        Audio out;
        for (long at = 0; at < std::lround(seconds * kRate); at += kBlock) {
            for (const Note& n : notes) {
                const long on = std::lround(n.at * kRate), off = std::lround((n.at + n.length) * kRate);
                if (on >= at && on < at + kBlock) synth.noteOn(n.key, n.strength);
                if (off >= at && off < at + kBlock) synth.noteOff(n.key);
            }
            float x[kBlock] = {};
            synth.render(x, kBlock);
            out.insert(out.end(), x, x + kBlock);
        }
        return out;
    }
};

int serve() {
    aloop::rtarena::init((size_t)16 << 20);
    auto bench = std::make_unique<Bench>();
    std::string line;
    textFile = "stdin";
    while (std::getline(std::cin, line)) {
        lineNumber++;
        std::istringstream words(line);
        const auto next = [&](auto& into) { if (!(words >> into)) stop("a line is: <tempo> <dials> (<dial> <place>)... <clips> (<seconds> <notes> (<at> <seconds> <key> <strength>)...)..."); };
        double tempo = 0.0;
        int dials = 0, clips = 0;
        next(tempo);
        next(dials);
        if (dials < 0 || dials > kMostPlaced) stop("a patch places at most " + std::to_string(kMostPlaced) + " dials");
        Sound sound{ "", "", {}, 0 };
        for (int k = 0; k < dials; k++) {
            std::string dial;
            float place = 0.0f;
            next(dial);
            next(place);
            sound.placed[sound.count++] = { dialNamed(dial), std::clamp(place, 0.0f, 1.0f) };
        }
        bench->synth.setTempo((float)tempo);
        next(clips);
        for (int c = 0; c < clips; c++) {
            double seconds = 0.0;
            int count = 0;
            next(seconds);
            next(count);
            std::vector<Note> notes((size_t)std::max(0, count));
            for (Note& n : notes) { next(n.at); next(n.length); next(n.key); next(n.strength); }
            bench->call(sound);
            const Audio x = bench->clip(notes, seconds);
            std::fwrite(x.data(), sizeof(float), x.size(), stdout);
        }
        std::fflush(stdout);
    }
    return 0;
}
}

int main(int argc, char** argv) {
    if (argc == 2 && std::string(argv[1]) == "--dials") {
        for (int n = 0; n < kDials; n++) {
            if (!Patch::has(n)) continue;
            std::printf("%s", plain(Patch::dialName(n)).c_str());
            for (const auto& [word, place] : wordsOf(n)) std::printf(" %s", word.c_str());
            std::printf("\n");
        }
        return 0;
    }
    if (argc == 2 && std::string(argv[1]) == "--serve") return serve();
    if (argc != 3) {
        std::fprintf(stderr, "usage: patch_bench <text file> <output folder>\n       patch_bench --dials\n       patch_bench --serve\n");
        return 2;
    }
    textFile = argv[1];
    const Book book = read(textFile);
    aloop::rtarena::init((size_t)16 << 20);
    auto bench = std::make_unique<Bench>();
    int silent = 0;
    for (const Play& p : book.plays) {
        Sound sound{ "", p.patch.c_str(), {}, 0 };
        for (const Placed& placed : book.patches.at(p.patch)) sound.placed[sound.count++] = placed;
        const Audio out = bench->play(sound, book.figures.at(p.figure), p.tempo, book.kit);
        double sum = 0.0;
        for (const float v : out) sum += (double)v * v;
        const float peak = Bench::peakOf(out.data(), (int)out.size());
        const int clipped = write24(std::string(argv[2]) + "/" + p.file + ".wav", out);
        const bool sounds = std::isfinite(sum) && peak > 1.0e-3f;
        silent += !sounds;
        std::printf("%s\t%s\t%.2f s\tpeak %.1f dBFS\tRMS %.1f dBFS%s\n", sounds ? "ok" : "SILENT", p.file.c_str(), (double)out.size() / kRate, 20.0 * std::log10(peak + 1.0e-9), 10.0 * std::log10(sum / (double)std::max<size_t>(1, out.size()) + 1.0e-18),
                    clipped ? ("\t" + std::to_string(clipped) + " samples over full scale").c_str() : "");
    }
    return silent ? 1 : 0;
}
