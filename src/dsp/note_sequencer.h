#ifndef ALOOP_NOTE_SEQUENCER_H
#define ALOOP_NOTE_SEQUENCER_H

#include "beat_timeline.h"
#include "note_pattern.h"
#include "spsc_ring.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <unistd.h>

namespace aloop {

enum class NoteTarget : uint8_t { None, Drum, Pitched };

class NoteSequencer {
public:
    struct SoundPoint { uint8_t lane; uint16_t value; };

    NoteSequencer() {
        resetPattern(m_pattern);
        std::fill(m_notBefore, m_notBefore + kMaxPatternNotes, kNever);
        std::fill(m_touchedAt, m_touchedAt + kAutomationLanes, kNever);
        loadDials();
    }

    bool keyDown(int note, int velocity) { return send({ kKeyDown, (uint8_t)(note & 127), (uint8_t)std::clamp(velocity, 1, 127), 0 }); }
    bool keyUp(int note) { return send({ kKeyUp, (uint8_t)(note & 127), 0, 0 }); }
    bool setMode(PlayMode mode) { return send({ kMode, (uint8_t)mode, 0, 0 }); }
    bool moveDial(int lane, float v01) { return send({ kDial, (uint8_t)lane, 0, packUnit(v01) }); }
    bool clear() { return send({ kClear, 0, 0, 0 }); }
    bool stop() { return send({ kStop, 0, 0, 0 }); }
    bool resume() { return send({ kResume, 0, 0, 0 }); }

    bool requestSnapshot() { return hand(kIdle, kCopyWanted); }
    bool takeSnapshot(NotePattern& out) {
        if (m_mailbox.load(std::memory_order_acquire) != kCopyReady) return false;
        out = m_mail;
        m_mailbox.store(kIdle, std::memory_order_release);
        return true;
    }
    bool loadPattern(const NotePattern& p) {
        if (m_mailbox.load(std::memory_order_acquire) != kIdle) return false;
        m_mail = p;
        m_mailbox.store(kLoadReady, std::memory_order_release);
        return true;
    }

    bool nextSoundPoint(int& lane, float& v01) {
        SoundPoint p;
        if (!m_sound.pop(p)) return false;
        lane = p.lane;
        v01 = unpackUnit(p.value);
        return true;
    }
    uint32_t orderSorts() const { return m_orderSorts; }
    void attachFollowerWake(int eventFd) { m_followerWakeFd.store(eventFd, std::memory_order_release); }
    bool wakesFollower() const { return m_followerWakeFd.load(std::memory_order_acquire) >= 0; }
    bool replaysSoundDials() const { return m_replaysSound.load(std::memory_order_relaxed); }
    int publishedMode() const { return m_publishedMode.load(std::memory_order_relaxed); }
    int publishedNotes() const { return m_publishedNotes.load(std::memory_order_relaxed); }
    int publishedPoints() const { return m_publishedPoints.load(std::memory_order_relaxed); }
    float publishedBeat() const { return m_publishedBeat.load(std::memory_order_relaxed); }
    float publishedLengthBeats() const { return m_publishedLength.load(std::memory_order_relaxed); }
    bool publishedStopped() const { return m_publishedStopped.load(std::memory_order_relaxed); }
    uint32_t onsets() const { return m_onsets.load(std::memory_order_relaxed); }
    uint32_t dropped() const { return m_dropped.load(std::memory_order_relaxed); }
    uint32_t skips() const { return m_skips.load(std::memory_order_relaxed); }
    uint32_t stacked() const { return m_stacked.load(std::memory_order_relaxed); }
    float worstLateSamples() const { return m_worstLate.load(std::memory_order_relaxed); }

    bool needsRun() const {
        return m_running || !m_commands.empty() || m_mailbox.load(std::memory_order_relaxed) == kLoadReady || m_mailbox.load(std::memory_order_relaxed) == kCopyWanted;
    }

    template <typename Sink>
    void run(const BeatSpan& span, Sink& sink) {
        m_eventCount = 0;
        m_block++;
        const bool follows = m_cursorValid && !span.jumped && std::fabs(span.start - m_cursor) < kTimelineJumpBeats;
        if (!follows) {
            releaseSounding(0);
            moveBeatOrigin(span.start - m_cursor);
            m_cursor = span.start;
            m_chase = true;
        }
        m_span = span;
        serveMailbox();
        Command c;
        while (m_commands.pop(c)) apply(c, sink);
        const double from = m_cursor;
        const double to = std::max(from, lastOnsetBound(span));
        const double playFrom = std::max(from, span.start - blockBeats(span));
        if (playFrom > from) m_skipsNow++;
        if (patternPlays()) {
            if (m_chase) chaseAutomation(from);
            replayPoints(from, to);
            playNotes(playFrom, to, sink);
        }
        if (m_mode == PlayMode::Repeat && m_heldCount > 0) repeatHeld(playFrom, to, sink);
        endDueNotes(to);
        m_cursor = to;
        m_cursorValid = true;
        m_chase = false;
        deliver(sink);
        m_running = m_mode != PlayMode::Free || !m_pattern.empty() || m_soundingCount > 0 || m_liveCount > 0;
        if (!m_running) m_cursorValid = false;
        publish();
        wakeFollowerIfOwed();
    }

    PlayMode mode() const { return m_mode; }
    const NotePattern& pattern() const { return m_pattern; }

private:
    enum : uint8_t { kKeyDown, kKeyUp, kMode, kDial, kClear, kStop, kResume };
    enum : uint8_t { kIdle, kCopyWanted, kCopyReady, kLoadReady };
    static constexpr int kMaxHeld = 32;
    static constexpr int kMaxSounding = 64;
    static constexpr int kMaxEvents = 256;
    static constexpr double kTouchBeats = 0.5;
    static constexpr double kNever = -1.0e18;
    static constexpr double kOnBeatTolerance = 1.0 / 64.0;
    static constexpr double kOnsetRoundingSamples = 1.0e-6;

    struct Command { uint8_t type; uint8_t a; uint8_t b; uint16_t value; };
    struct Held { uint8_t note; uint8_t velocity; bool down; };
    struct Sounding { uint8_t note; double endBeat; };
    struct Event { int offset; bool on; uint8_t note; uint8_t velocity; uint16_t order; };
    struct Play { uint16_t tick; uint16_t index; };

    bool send(const Command& c) { return m_commands.push(c); }
    bool hand(uint8_t from, uint8_t to) {
        uint8_t expected = from;
        return m_mailbox.compare_exchange_strong(expected, to, std::memory_order_acq_rel);
    }

    static double blockBeats(const BeatSpan& span) { return (double)span.frames * span.beatsPerSample; }
    static double lastOnsetBound(const BeatSpan& span) { return span.start + ((double)span.frames - 1.0 + kOnsetRoundingSamples) * span.beatsPerSample; }

    void moveBeatOrigin(double beats) {
        m_arpOriginBeat += beats;
        std::fill(m_notBefore, m_notBefore + kMaxPatternNotes, kNever);
        for (double& at : m_touchedAt) at += beats;
        for (double& at : m_takenAt) at += beats;
    }

    void serveMailbox() {
        const uint8_t state = m_mailbox.load(std::memory_order_acquire);
        if (state == kCopyWanted) {
            m_mail = m_pattern;
            m_mailbox.store(kCopyReady, std::memory_order_release);
            m_followerWakeOwed = true;
        } else if (state == kLoadReady) {
            releaseSounding(0);
            m_pattern = m_mail;
            m_mailbox.store(kIdle, std::memory_order_release);
            m_followerWakeOwed = true;
            std::fill(m_notBefore, m_notBefore + kMaxPatternNotes, kNever);
            std::fill(m_touchedAt, m_touchedAt + kAutomationLanes, kNever);
            loadDials();
            m_stopped = false;
            m_chase = true;
        }
    }

    void wakeFollowerIfOwed() {
        if (!m_followerWakeOwed) return;
        m_followerWakeOwed = false;
        const int fd = m_followerWakeFd.load(std::memory_order_relaxed);
        if (fd < 0) return;
        const uint64_t one = 1;
        const ssize_t wrote = ::write(fd, &one, sizeof one);
        (void)wrote;
    }

    void loadDials() {
        for (int page = 0; page < kPlayPages; page++)
            for (int d = 0; d < kPlayDials; d++) m_dial[page][d] = unpackUnit(m_pattern.dial[page][d]);
        decodeDials();
        m_orderStale = true;
        countSoundPoints();
    }

    static bool reordersNotes(const SequenceSettings& was, const SequenceSettings& now) {
        return was.lengthTicks != now.lengthTicks || was.gridTicks != now.gridTicks || was.quantize != now.quantize || was.swing != now.swing;
    }

    void decodeDials() {
        m_arp = arpSettings(m_dial[kArpPage]);
        const SequenceSettings was = m_seq;
        m_seq = sequenceSettings(m_dial[kSequencePage]);
        if (reordersNotes(was, m_seq)) m_orderStale = true;
    }

    bool patternPlays() const { return !m_stopped && !m_pattern.empty(); }
    bool capturing() const { return m_mode == PlayMode::Sequence && m_seq.capture && !m_stopped; }
    double lengthBeats() const { return (double)m_seq.lengthTicks / kTicksPerBeat; }

    double positionTicks(double beat) const {
        const double len = lengthBeats();
        return (beat - std::floor(beat / len) * len) * kTicksPerBeat;
    }
    int tickAt(double beat) const { return (int)std::lround(positionTicks(beat)) % m_seq.lengthTicks; }

    int offsetOf(double beat) {
        const double exact = (beat - m_span.start) / m_span.beatsPerSample;
        const int offset = std::clamp((int)std::ceil(exact - kOnsetRoundingSamples), 0, m_span.frames - 1);
        const float late = (float)((double)offset - exact);
        if (late > m_worstLateNow) m_worstLateNow = late;
        return offset;
    }

    bool struckAt(int note, int offset) const { return m_onsetBlock[note] == m_block && m_onsetOffset[note] == offset; }

    void emit(int offset, bool on, int note, int velocity) {
        if (m_eventCount >= kMaxEvents) { m_droppedNow++; return; }
        if (on) {
            m_onsetBlock[note] = m_block;
            m_onsetOffset[note] = offset;
        }
        m_events[m_eventCount] = Event{ offset, on, (uint8_t)note, (uint8_t)velocity, (uint16_t)m_eventCount };
        m_eventCount++;
    }

    void endSounding(int i, int offset) {
        if (!m_live[m_sounding[i].note]) emit(offset, false, m_sounding[i].note, 0);
        m_sounding[i] = m_sounding[--m_soundingCount];
    }

    void releaseSounding(int offset) {
        while (m_soundingCount > 0) endSounding(m_soundingCount - 1, offset);
    }

    void endDueNotes(double to) {
        for (int i = m_soundingCount - 1; i >= 0; i--)
            if (m_sounding[i].endBeat < to) endSounding(i, std::clamp((int)std::ceil((m_sounding[i].endBeat - m_span.start) / m_span.beatsPerSample), 0, m_span.frames - 1));
    }

    void startNote(double beat, int note, int velocity, double lengthInBeats) {
        const int offset = offsetOf(beat);
        if (struckAt(note, offset)) { m_stackedNow++; return; }
        for (int i = m_soundingCount - 1; i >= 0; i--)
            if (m_sounding[i].note == note) {
                const double end = std::min(m_sounding[i].endBeat, beat);
                endSounding(i, std::clamp((int)std::ceil((end - m_span.start) / m_span.beatsPerSample), 0, offset));
            }
        if (m_soundingCount == kMaxSounding) endSounding(0, offset);
        emit(offset, true, note, velocity);
        m_sounding[m_soundingCount++] = Sounding{ (uint8_t)note, beat + lengthInBeats };
        m_onsetsNow++;
    }

    static int accented(int velocity, float accent, double beat) {
        const double fromBeat = std::fabs(beat - std::round(beat));
        if (fromBeat < kOnBeatTolerance) return velocity;
        return std::max(1, (int)std::lround((float)velocity * (1.0f - 0.75f * accent)));
    }

    static int transposed(int note, int semitones) {
        int n = note + semitones;
        while (n > 127) n -= 12;
        while (n < 0) n += 12;
        return n;
    }

    template <typename Sink>
    void repeatHeld(double from, double to, Sink& sink) {
        const double step = (double)m_arp.stepTicks / kTicksPerBeat;
        for (double k = std::floor(from / step) - 1.0; k * step < to; k += 1.0) {
            const double beat = swungStepBeat(k, step);
            if (beat < from || beat >= to) continue;
            strike(beat, k, step, step * (double)m_arp.gate, sink);
        }
    }

    double swungStepBeat(double k, double step) const {
        const bool odd = std::fmod(std::fabs(k), 2.0) == 1.0;
        return k * step + (odd ? (double)m_arp.swing * step / 3.0 : 0.0);
    }

    double firstStepFrom(double beat, double step) const {
        double k = std::floor(beat / step) - 1.0;
        while (swungStepBeat(k, step) < beat) k += 1.0;
        return k;
    }

    static uint32_t hashOfStep(double k) {
        uint64_t z = (uint64_t)(int64_t)k + 0x9e3779b97f4a7c15ull;
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        return (uint32_t)(z ^ (z >> 31));
    }

    template <typename Sink>
    void strike(double beat, double k, double step, double length, Sink& sink) {
        const double gridBeat = k * step;
        Held pitched[kMaxHeld];
        int n = 0;
        for (int i = 0; i < m_heldCount; i++) {
            const NoteTarget target = sink.target(m_held[i].note);
            if (target == NoteTarget::Drum) startNote(beat, m_held[i].note, accented(m_held[i].velocity, m_arp.accent, gridBeat), length);
            else if (target == NoteTarget::Pitched) pitched[n++] = m_held[i];
        }
        if (n == 0) return;
        if (m_arp.direction != ArpDirection::AsPlayed)
            std::sort(pitched, pitched + n, [](const Held& a, const Held& b) { return a.note < b.note; });
        const int total = n * m_arp.octaves;
        const double stepsIntoChord = std::max(0.0, k - firstStepFrom(m_arpOriginBeat, step));
        const int i = arpIndex(total, (uint64_t)stepsIntoChord, hashOfStep(k));
        const Held& h = pitched[i % n];
        startNote(beat, transposed(h.note, 12 * (i / n) + m_arp.transpose), accented(h.velocity, m_arp.accent, gridBeat), length);
    }

    int arpIndex(int total, uint64_t stepsIntoChord, uint32_t stepHash) const {
        switch (m_arp.direction) {
            case ArpDirection::Down: return total - 1 - (int)(stepsIntoChord % (uint64_t)total);
            case ArpDirection::UpDown: {
                const int period = std::max(1, 2 * total - 2);
                const int i = (int)(stepsIntoChord % (uint64_t)period);
                return i < total ? i : period - i;
            }
            case ArpDirection::Random: return (int)(stepHash % (uint32_t)total);
            case ArpDirection::Up:
            case ArpDirection::AsPlayed: break;
        }
        return (int)(stepsIntoChord % (uint64_t)total);
    }

    int playTickOf(int tick) const {
        const double grid = m_seq.gridTicks;
        const double cell = std::round((double)tick / grid);
        double t = (double)tick + (double)m_seq.quantize * (cell * grid - (double)tick);
        if (std::fmod(cell, 2.0) == 1.0) t += (double)m_seq.swing * grid / 3.0;
        return (int)std::lround(t) % m_seq.lengthTicks;
    }

    void orderNotes() {
        m_orderStale = false;
        m_orderSorts++;
        m_orderCount = 0;
        for (int i = 0; i < m_pattern.noteCount; i++) {
            if (m_pattern.notes[i].tick >= m_seq.lengthTicks) continue;
            m_order[m_orderCount++] = Play{ (uint16_t)playTickOf(m_pattern.notes[i].tick), (uint16_t)i };
        }
        std::sort(m_order, m_order + m_orderCount, [](const Play& a, const Play& b) { return a.tick != b.tick ? a.tick < b.tick : a.index < b.index; });
    }

    template <typename Fire>
    void overPasses(double from, double to, Fire fire) const {
        const double len = lengthBeats();
        for (double base = std::floor(from / len) * len; base < to; base += len)
            fire(base, std::max(0.0, (from - base) * kTicksPerBeat), (to - base) * kTicksPerBeat);
    }

    template <typename Sink>
    void playNotes(double from, double to, Sink& sink) {
        if (m_orderStale) orderNotes();
        overPasses(from, to, [&](double base, double firstTick, double endTick) {
            const Play* p = std::lower_bound(m_order, m_order + m_orderCount, firstTick, [](const Play& a, double t) { return (double)a.tick < t; });
            for (; p != m_order + m_orderCount && (double)p->tick < endTick; p++) {
                const PatternNote& note = m_pattern.notes[p->index];
                const double beat = base + (double)p->tick / kTicksPerBeat;
                if (beat < m_notBefore[p->index]) continue;
                const NoteTarget target = sink.target(note.note);
                if (target == NoteTarget::None) continue;
                const int pitch = target == NoteTarget::Pitched ? transposed(note.note, m_seq.transpose) : note.note;
                startNote(beat, pitch, accented(note.velocity, m_seq.accent, beat), std::max(1.0, (double)note.lengthTicks * (double)m_seq.gateScale) / kTicksPerBeat);
            }
        });
    }

    void replayPoints(double from, double to) {
        overPasses(from, to, [&](double base, double firstTick, double endTick) {
            const PatternPoint* const first = m_pattern.points;
            const PatternPoint* const end = first + m_pattern.pointCount;
            const PatternPoint* p = std::lower_bound(first, end, firstTick, [](const PatternPoint& a, double t) { return (double)a.tick < t; });
            for (; p != end && (double)p->tick < endTick && p->tick < m_seq.lengthTicks; p++)
                if (base + (double)p->tick / kTicksPerBeat - m_touchedAt[p->lane] >= kTouchBeats) replay(*p);
        });
    }

    void chaseAutomation(double beat) {
        if (m_pattern.pointCount == 0) return;
        const PatternPoint* latest[kAutomationLanes] = {};
        const PatternPoint* last[kAutomationLanes] = {};
        const double tick = positionTicks(beat);
        for (int i = 0; i < m_pattern.pointCount; i++) {
            const PatternPoint& p = m_pattern.points[i];
            if (p.tick >= m_seq.lengthTicks) break;
            last[p.lane] = &p;
            if ((double)p.tick < tick) latest[p.lane] = &p;
        }
        for (int lane = 0; lane < kAutomationLanes; lane++) {
            const PatternPoint* p = latest[lane] ? latest[lane] : last[lane];
            if (p) replay(*p);
        }
    }

    void replay(const PatternPoint& p) {
        if (isSoundLane(p.lane)) {
            if (!m_sound.push(SoundPoint{ p.lane, p.value })) m_droppedNow++;
            m_followerWakeOwed = true;
            return;
        }
        m_dial[p.lane / kPlayDials][p.lane % kPlayDials] = unpackUnit(p.value);
        decodeDials();
    }

    template <typename Sink>
    void apply(const Command& c, Sink& sink) {
        switch (c.type) {
            case kKeyDown: m_mode == PlayMode::Repeat ? hold(c.a, c.b) : playLive(c.a, c.b, sink); break;
            case kKeyUp: letGo(c.a); break;
            case kMode: changeMode((PlayMode)c.a); break;
            case kDial: turnDial(c.a, c.value); break;
            case kClear: clearAll(); break;
            case kStop:
                m_stopped = !m_pattern.empty();
                m_heldCount = 0;
                releaseSounding(0);
                break;
            case kResume:
                m_chase = m_stopped;
                m_stopped = false;
                break;
            default: break;
        }
    }

    bool anyKeyDown() const {
        for (int i = 0; i < m_heldCount; i++) if (m_held[i].down) return true;
        return false;
    }

    void dropHeld(int i) {
        for (int j = i + 1; j < m_heldCount; j++) m_held[j - 1] = m_held[j];
        m_heldCount--;
    }

    void hold(uint8_t note, uint8_t velocity) {
        if (!anyKeyDown()) {
            m_heldCount = 0;
            m_arpOriginBeat = m_span.start;
        }
        for (int i = 0; i < m_heldCount; i++) if (m_held[i].note == note) { dropHeld(i); break; }
        if (m_heldCount == kMaxHeld) dropHeld(0);
        m_held[m_heldCount++] = Held{ note, velocity, true };
    }

    void letGo(uint8_t note) {
        for (int i = 0; i < m_heldCount; i++) {
            if (m_held[i].note != note) continue;
            m_held[i].down = false;
            if (!m_arp.latch) dropHeld(i);
            break;
        }
        if (!m_live[note]) return;
        m_live[note] = false;
        m_liveCount--;
        for (int i = m_soundingCount - 1; i >= 0; i--) if (m_sounding[i].note == note) m_sounding[i] = m_sounding[--m_soundingCount];
        emit(0, false, note, 0);
        captureNote(note);
    }

    template <typename Sink>
    void playLive(uint8_t note, uint8_t velocity, Sink&) {
        captureNote(note);
        if (!m_live[note]) m_liveCount++;
        m_live[note] = true;
        emit(0, true, note, velocity);
        if (!capturing()) return;
        m_takenAt[note] = m_span.start;
        m_takenVelocity[note] = velocity;
        m_takenTick[note] = (uint16_t)tickAt(m_span.start);
    }

    void captureNote(int note) {
        if (m_takenVelocity[note] == 0) return;
        const double held = (m_span.start - m_takenAt[note]) * kTicksPerBeat;
        const int length = std::clamp((int)std::lround(held), 1, m_seq.lengthTicks);
        const PatternNote taken{ m_takenTick[note], (uint16_t)length, (uint8_t)note, m_takenVelocity[note] };
        m_takenVelocity[note] = 0;
        if (m_pattern.noteCount == kMaxPatternNotes) { m_droppedNow++; return; }
        int at = m_pattern.noteCount;
        while (at > 0 && m_pattern.notes[at - 1].tick > taken.tick) {
            m_pattern.notes[at] = m_pattern.notes[at - 1];
            m_notBefore[at] = m_notBefore[at - 1];
            at--;
        }
        m_pattern.notes[at] = taken;
        m_notBefore[at] = m_takenAt[note] + 0.5 * lengthBeats();
        m_pattern.noteCount++;
        m_orderStale = true;
    }

    void captureHeldNotes() {
        for (int note = 0; note < 128; note++) captureNote(note);
    }

    void changeMode(PlayMode mode) {
        if (mode == m_mode) return;
        captureHeldNotes();
        if (m_mode == PlayMode::Repeat) m_heldCount = 0;
        m_mode = mode;
    }

    void turnDial(uint8_t lane, uint16_t value) {
        if (!isSoundLane(lane)) {
            const int page = lane / kPlayDials, dial = lane % kPlayDials;
            if (page >= kPlayPages) return;
            if (lane == playLane(kSequencePage, kSeqLength)) captureHeldNotes();
            m_pattern.dial[page][dial] = value;
            m_dial[page][dial] = unpackUnit(value);
            decodeDials();
            if (!m_arp.latch) for (int i = m_heldCount - 1; i >= 0; i--) if (!m_held[i].down) dropHeld(i);
            if (isSettingLane(lane)) return;
        }
        const bool loops = capturing() || (!isSoundLane(lane) && patternPlays());
        if (loops) capturePoint(lane, value);
    }

    void erasePoints(int lane, int firstTick, int lastTick) {
        int kept = 0;
        for (int i = 0; i < m_pattern.pointCount; i++) {
            const PatternPoint& p = m_pattern.points[i];
            const bool inside = firstTick <= lastTick ? p.tick >= firstTick && p.tick <= lastTick : p.tick >= firstTick || p.tick <= lastTick;
            if (p.lane == lane && inside) continue;
            m_pattern.points[kept++] = p;
        }
        m_pattern.pointCount = (uint16_t)kept;
    }

    void capturePoint(uint8_t lane, uint16_t value) {
        const double beat = m_span.start;
        const int tick = tickAt(beat);
        const bool sameMove = beat - m_touchedAt[lane] < kTouchBeats;
        const int first = sameMove && m_touchedTick[lane] != tick ? (m_touchedTick[lane] + 1) % m_seq.lengthTicks : tick;
        erasePoints(lane, first, tick);
        m_touchedAt[lane] = beat;
        m_touchedTick[lane] = (uint16_t)tick;
        if (m_pattern.pointCount == kMaxPatternPoints) { m_droppedNow++; return; }
        int at = m_pattern.pointCount;
        while (at > 0 && m_pattern.points[at - 1].tick > tick) {
            m_pattern.points[at] = m_pattern.points[at - 1];
            at--;
        }
        m_pattern.points[at] = PatternPoint{ (uint16_t)tick, value, lane, 0 };
        m_pattern.pointCount++;
        countSoundPoints();
    }

    void countSoundPoints() {
        m_soundPoints = 0;
        for (int i = 0; i < m_pattern.pointCount; i++) if (isSoundLane(m_pattern.points[i].lane)) m_soundPoints++;
    }

    void clearAll() {
        releaseSounding(0);
        m_heldCount = 0;
        resetPattern(m_pattern);
        std::fill(m_takenVelocity, m_takenVelocity + 128, (uint8_t)0);
        std::fill(m_touchedAt, m_touchedAt + kAutomationLanes, kNever);
        loadDials();
        m_stopped = false;
    }

    template <typename Sink>
    void deliver(Sink& sink) {
        if (m_eventCount == 0) return;
        std::sort(m_events, m_events + m_eventCount, [](const Event& a, const Event& b) { return a.offset != b.offset ? a.offset < b.offset : a.order < b.order; });
        for (int i = 0; i < m_eventCount; i++) {
            const Event& e = m_events[i];
            if (e.on) sink.noteOn(e.offset, e.note, e.velocity);
            else sink.noteOff(e.offset, e.note);
        }
    }

    void publish() {
        m_publishedMode.store((int)m_mode, std::memory_order_relaxed);
        m_publishedNotes.store(m_pattern.noteCount, std::memory_order_relaxed);
        m_publishedPoints.store(m_pattern.pointCount, std::memory_order_relaxed);
        m_publishedStopped.store(m_stopped, std::memory_order_relaxed);
        m_replaysSound.store(m_soundPoints > 0 && patternPlays(), std::memory_order_relaxed);
        m_publishedLength.store((float)lengthBeats(), std::memory_order_relaxed);
        m_publishedBeat.store((float)(positionTicks(m_cursor) / kTicksPerBeat), std::memory_order_relaxed);
        m_worstLate.store(m_worstLateNow, std::memory_order_relaxed);
        m_onsets.store(m_onsetsNow, std::memory_order_relaxed);
        m_dropped.store(m_droppedNow, std::memory_order_relaxed);
        m_skips.store(m_skipsNow, std::memory_order_relaxed);
        m_stacked.store(m_stackedNow, std::memory_order_relaxed);
    }

    SpscRing<Command, 256> m_commands;
    SpscRing<SoundPoint, 256> m_sound;
    std::atomic<uint8_t> m_mailbox{kIdle};
    NotePattern m_mail = {};

    NotePattern m_pattern = {};
    double m_notBefore[kMaxPatternNotes] = {};
    Play m_order[kMaxPatternNotes] = {};
    int m_orderCount = 0;
    bool m_orderStale = true;
    uint32_t m_orderSorts = 0;
    bool m_followerWakeOwed = false;
    std::atomic<int> m_followerWakeFd{-1};
    int m_soundPoints = 0;

    float m_dial[kPlayPages][kPlayDials] = {};
    ArpSettings m_arp = {};
    SequenceSettings m_seq = {};
    PlayMode m_mode = PlayMode::Free;
    bool m_stopped = false;
    bool m_running = false;

    BeatSpan m_span;
    double m_cursor = 0.0;
    bool m_cursorValid = false;
    bool m_chase = false;

    Held m_held[kMaxHeld] = {};
    int m_heldCount = 0;
    double m_arpOriginBeat = 0.0;

    bool m_live[128] = {};
    int m_liveCount = 0;
    double m_takenAt[128] = {};
    uint16_t m_takenTick[128] = {};
    uint8_t m_takenVelocity[128] = {};
    double m_touchedAt[kAutomationLanes] = {};
    uint16_t m_touchedTick[kAutomationLanes] = {};

    Sounding m_sounding[kMaxSounding] = {};
    int m_soundingCount = 0;
    Event m_events[kMaxEvents] = {};
    int m_eventCount = 0;
    uint32_t m_block = 0;
    uint32_t m_onsetBlock[128] = {};
    int m_onsetOffset[128] = {};

    float m_worstLateNow = 0.0f;
    uint32_t m_onsetsNow = 0;
    uint32_t m_droppedNow = 0;
    uint32_t m_skipsNow = 0;
    uint32_t m_stackedNow = 0;
    std::atomic<int> m_publishedMode{0};
    std::atomic<int> m_publishedNotes{0};
    std::atomic<int> m_publishedPoints{0};
    std::atomic<float> m_publishedBeat{0.0f};
    std::atomic<float> m_publishedLength{(float)kPatternBeats};
    std::atomic<bool> m_publishedStopped{false};
    std::atomic<bool> m_replaysSound{false};
    std::atomic<uint32_t> m_onsets{0};
    std::atomic<uint32_t> m_dropped{0};
    std::atomic<uint32_t> m_skips{0};
    std::atomic<uint32_t> m_stacked{0};
    std::atomic<float> m_worstLate{0.0f};
};

}
#endif
