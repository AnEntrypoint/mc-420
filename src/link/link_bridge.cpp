#include "link_bridge.h"

#include "../dsp/event_wake.h"
#include "loop_steering.h"
#include "peer_meeting.h"

#include <sys/eventfd.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <ctime>
#include <mutex>
#include <optional>
#include <utility>

#if __has_include(<ableton/Link.hpp>)
#include <ableton/Link.hpp>
#define ALOOP_HAVE_LINK 1
#endif

namespace aloop {

namespace {
std::atomic<bool> g_weSetTempo{false};
std::atomic<double> g_ownedBpm{0.0};
std::atomic<double> g_loopPhaseQuantumBeats{0.0};
std::atomic<bool> g_localTransportRunning{true};

std::atomic<bool> g_havePhaseImpose{false};
std::atomic<double> g_imposeBeat{0.0};
std::atomic<double> g_imposeQuantum{16.0};
std::atomic<int64_t> g_imposeAtMicros{0};

LoopPhaseCell g_loopPhase;

#ifdef ALOOP_HAVE_LINK
std::atomic<int> g_lastLoggedPeers{-1};
std::atomic<double> g_lastLoggedTempo{-1.0};
std::atomic<std::size_t> g_pendingPeers{0};
std::atomic<double> g_pendingTempo{120.0};
std::atomic<bool> g_havePendingPeers{false};
std::atomic<bool> g_havePendingTempo{false};

constexpr double kWholeTimelineQuantum = 16777216.0;
constexpr double kSameTempoBpm = 0.02;
constexpr double kSamePhaseSeconds = 0.005;

std::atomic<int> g_rebaseSeq{0};
std::atomic<int64_t> g_phaseImposedMicros{INT64_MIN / 2};
constexpr int64_t kImposedLoopIsHeardWithinMicros = 500000;

struct TempoImposeMailbox {
    uint64_t postedSeq  = 0;
    uint64_t appliedSeq = 0;
    double   bpm        = 0.0;
    std::chrono::microseconds atLinkMicros{0};
    bool pending() const { return postedSeq != appliedSeq; }
};

std::mutex g_projectionGuard;
TempoImposeMailbox g_tempoMailbox;
LoopSteering g_loopSteering;

int64_t monotonicMicros() {
    timespec t{};
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (int64_t)t.tv_sec * 1000000 + t.tv_nsec / 1000;
}

using SessionState = decltype(std::declval<ableton::Link&>().captureAppSessionState());

ableton::Link* linkOf(const std::atomic<void*>& link) {
    return static_cast<ableton::Link*>(link.load());
}

std::optional<SessionState> g_ourLine;
PeerMeeting g_meeting;

struct ProjectedState {
    SessionState state;
    uint64_t     includedSeq = 0;
    double       imposedBpm  = 0.0;
};

ProjectedState captureProjected(ableton::Link& l, const std::lock_guard<std::mutex>&) {
    ProjectedState p{g_ourLine ? *g_ourLine : l.captureAppSessionState(), g_tempoMailbox.postedSeq, 0.0};
    if (g_tempoMailbox.pending()) {
        p.state.setTempo(g_tempoMailbox.bpm, g_tempoMailbox.atLinkMicros);
        p.imposedBpm = g_tempoMailbox.bpm;
    }
    return p;
}

ProjectedState captureProjected(ableton::Link& l) {
    const std::lock_guard<std::mutex> guard(g_projectionGuard);
    return captureProjected(l, guard);
}

void postTempoImpose(ableton::Link& l, double bpm) {
    const std::lock_guard<std::mutex> guard(g_projectionGuard);
    g_tempoMailbox.bpm = bpm;
    g_tempoMailbox.atLinkMicros = l.clock().micros();
    g_tempoMailbox.postedSeq++;
}

void tellLink(ableton::Link& l, const SessionState& ours) {
    const auto now = l.clock().micros();
    SessionState session = l.captureAppSessionState();
    session.setTempo(ours.tempo(), now);
    session.forceBeatAtTime(ours.beatAtTime(now, kWholeTimelineQuantum), now, kWholeTimelineQuantum);
    session.forceBeatAtTime(ours.beatAtTime(now, kLinkQuantum), now, kLinkQuantum);
    l.commitAppSessionState(session);
}

void holdAsOurs(const SessionState& state) {
    const std::lock_guard<std::mutex> guard(g_projectionGuard);
    g_ourLine = state;
}

void commitProjected(ableton::Link& l, const ProjectedState& p) {
    holdAsOurs(p.state);
    tellLink(l, p.state);
    if (p.imposedBpm <= 0.0) return;
    {
        const std::lock_guard<std::mutex> guard(g_projectionGuard);
        if (p.includedSeq <= g_tempoMailbox.appliedSeq) return;
        g_tempoMailbox.appliedSeq = p.includedSeq;
    }
    fprintf(stderr, "[link] first loop owns the tempo: session set to %.3f bpm, %u peer(s) follow\n",
            p.imposedBpm, (unsigned)l.numPeers());
}

bool samePhase(const SessionState& a, const SessionState& b, std::chrono::microseconds at, double quantum) {
    const double apart = std::remainder(a.beatAtTime(at, quantum) - b.beatAtTime(at, quantum), quantum);
    return std::fabs(apart) * 60.0 / a.tempo() < kSamePhaseSeconds;
}

void meetPeers(ableton::Link& l) {
    const std::size_t peersBefore = l.numPeers();
    const SessionState session = l.captureAppSessionState();
    const SessionState ours = captureProjected(l).state;
    const auto now = l.clock().micros();
    const double loopQuantum = g_loopPhaseQuantumBeats.load(std::memory_order_relaxed);
    PeerMeeting::Seen seen;
    seen.peers = (int)peersBefore;
    seen.loopsAreOurs = g_weSetTempo.load(std::memory_order_relaxed) || g_loopPhase.read().fresh(monotonicMicros());
    seen.sameTempo = std::fabs(session.tempo() - ours.tempo()) < kSameTempoBpm;
    seen.samePhase = samePhase(session, ours, now, kLinkQuantum)
        && (loopQuantum < 1.0 || samePhase(session, ours, now, loopQuantum));
    const bool wasApart = g_meeting.apart();
    const PeerMeeting::Step step = g_meeting.tick(seen);
    if (step == PeerMeeting::Step::KeepOursAndTellLink) {
        tellLink(l, ours);
        fprintf(stderr, "[link] our tempo and phase stand: session told %.3f bpm, %d peer(s)\n", ours.tempo(), seen.peers);
    }
    if (step == PeerMeeting::Step::FollowSession && l.numPeers() == peersBefore) holdAsOurs(session);
    if (g_meeting.apart() && !wasApart)
        fprintf(stderr, "[link] a peer keeps its own %.3f bpm: our loops and clock stay at %.3f bpm\n", session.tempo(), ours.tempo());
}

double playedLoopBeats(int64_t now) {
    if (g_havePhaseImpose.load(std::memory_order_acquire)) return 0.0;
    const LoopPhase loop = g_loopPhase.read();
    if (loop.fresh(now)) return loop.loopBeats;
    const bool justImposed = now - g_phaseImposedMicros.load(std::memory_order_relaxed) < kImposedLoopIsHeardWithinMicros;
    return justImposed ? g_imposeQuantum.load(std::memory_order_relaxed) : 0.0;
}

bool applyTempoImpose(ableton::Link& l) {
    const ProjectedState p = captureProjected(l);
    if (p.imposedBpm <= 0.0) return false;
    commitProjected(l, p);
    return true;
}

bool applyPhaseImpose(ableton::Link& l) {
    if (!g_havePhaseImpose.exchange(false, std::memory_order_acquire)) return false;
    const double beat = g_imposeBeat.load(std::memory_order_relaxed);
    const double quantum = g_imposeQuantum.load(std::memory_order_relaxed);
    const int64_t atMonotonicMicros = g_imposeAtMicros.load(std::memory_order_relaxed);
    const int64_t monotonicBefore = monotonicMicros();
    const int64_t linkNowMicros = (int64_t)l.clock().micros().count();
    const int64_t monotonicAfter = monotonicMicros();
    const int64_t atMicros = atMonotonicMicros + linkNowMicros - (monotonicBefore + (monotonicAfter - monotonicBefore) / 2);
    ProjectedState p = captureProjected(l);
    p.state.forceBeatAtTime(beat, std::chrono::microseconds(atMicros), quantum);
    commitProjected(l, p);
    g_phaseImposedMicros.store(monotonicAfter, std::memory_order_relaxed);
    g_rebaseSeq.fetch_add(1, std::memory_order_release);
    fprintf(stderr, "[link] first loop owns the phase: session beat %.3f forced at t=%lldus (quantum %.3f), %u peer(s) follow\n",
            beat, (long long)atMicros, quantum, (unsigned)l.numPeers());
    g_loopSteering.reset();
    return true;
}
#endif
}

LinkBridge::LinkBridge() : wakeFd_(eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC)) {}

LinkBridge::~LinkBridge() {
    if (wakeFd_ >= 0) close(wakeFd_);
}

void LinkBridge::signalWake() const {
    wakeEventFd(wakeFd_);
}

void LinkBridge::drainWake() const {
    if (wakeFd_ < 0) return;
    uint64_t count = 0;
    while (read(wakeFd_, &count, sizeof count) == (ssize_t)sizeof count) {}
}

void LinkBridge::start(double sampleRate, bool enabled) {
    (void)sampleRate;
    if (!enabled) { fprintf(stderr, "[link] disabled by config\n"); return; }
#ifdef ALOOP_HAVE_LINK
    auto* l = new ableton::Link(120.0);
    l->enableStartStopSync(false);

    l->setNumPeersCallback([](std::size_t peers) {
        g_pendingPeers.store(peers, std::memory_order_relaxed);
        g_havePendingPeers.store(true, std::memory_order_release);
    });
    l->setTempoCallback([](double bpm) {
        g_pendingTempo.store(bpm, std::memory_order_relaxed);
        g_havePendingTempo.store(true, std::memory_order_release);
    });

    holdAsOurs(l->captureAppSessionState());
    link_.store(l);
    const double ownedBeforeStart = g_ownedBpm.load();
    if (g_weSetTempo.load() && ownedBeforeStart > 1.0) imposeTempo(ownedBeforeStart);
    fprintf(stderr, "[link] local session runs (Ableton Link, clock-only: tempo and phase shared, transport local, quantum %.1f)\n",
            kLinkQuantum);
    signalWake();
#else
    fprintf(stderr, "[link] built without the Link submodule — Link inactive\n");
#endif
}

void LinkBridge::joinNetwork(bool join) {
#ifdef ALOOP_HAVE_LINK
    auto* l = linkOf(link_);
    if (!l || l->isEnabled() == join) return;
    l->enable(join);
    fprintf(stderr, "[link] %s\n", join ? "joined the network, peers can find us" : "left the network, the local session runs on");
#else
    (void)join;
#endif
}

void LinkBridge::stop() {
#ifdef ALOOP_HAVE_LINK
    if (link_) { delete static_cast<ableton::Link*>(link_.load(std::memory_order_acquire)); link_ = nullptr; }
    const std::lock_guard<std::mutex> guard(g_projectionGuard);
    g_ourLine.reset();
#endif
}

void LinkBridge::controlTick() {
    drainWake();
#ifdef ALOOP_HAVE_LINK
    auto* l = linkOf(link_);
    if (!l) return;

    if (g_havePendingPeers.exchange(false, std::memory_order_acquire)) {
        int peers = (int)g_pendingPeers.load(std::memory_order_relaxed);
        if (peers != g_lastLoggedPeers.load(std::memory_order_relaxed)) {
            g_lastLoggedPeers.store(peers, std::memory_order_relaxed);
            fprintf(stderr, "[link] peers now %d\n", peers);
        }
    }
    if (g_havePendingTempo.exchange(false, std::memory_order_acquire)) {
        double bpm = g_pendingTempo.load(std::memory_order_relaxed);
        if (bpm != g_lastLoggedTempo.load(std::memory_order_relaxed)) {
            g_lastLoggedTempo.store(bpm, std::memory_order_relaxed);
            fprintf(stderr, "[link] session tempo now %.3f bpm\n", bpm);
        }
    }
    const bool tempoApplied = applyTempoImpose(*l);
    const bool phaseApplied = applyPhaseImpose(*l);
    if (!tempoApplied && !phaseApplied) meetPeers(*l);
    if (!phaseApplied) followLoops();
    publishSnapshot();
#endif
}

void LinkBridge::applyPending() {
    drainWake();
#ifdef ALOOP_HAVE_LINK
    auto* l = linkOf(link_);
    if (!l) return;
    const bool tempoApplied = applyTempoImpose(*l);
    const bool phaseApplied = applyPhaseImpose(*l);
    if (tempoApplied || phaseApplied) publishSnapshot();
#endif
}

void LinkBridge::followLoops() {
#ifdef ALOOP_HAVE_LINK
    auto* l = linkOf(link_);
    const LoopPhase loop = g_loopPhase.read();
    if (l->numPeers() > 0 || !loop.fresh(monotonicMicros())) {
        g_loopSteering.reset();
        return;
    }
    ProjectedState p = captureProjected(*l);
    const auto linkNow = l->clock().micros();
    const int64_t now = monotonicMicros();
    const double error = loop.errorBeats(now, p.state.tempo(), p.state.phaseAtTime(linkNow, loop.loopBeats));
    const double step = g_loopSteering.stepBeats(error, loop.loopBeats, p.state.tempo());
    if (step == 0.0) return;
    p.state.forceBeatAtTime(p.state.beatAtTime(linkNow, kLinkQuantum) + step, linkNow, kLinkQuantum);
    commitProjected(*l, p);
#endif
}

void LinkBridge::publishLoopPhase(int64_t atMicros, double phaseBeats, double loopBeats) {
    g_loopPhase.write({atMicros, phaseBeats, loopBeats});
}

void LinkBridge::publishSnapshot() {
#ifdef ALOOP_HAVE_LINK
    auto* l = linkOf(link_);
    if (!l) return;
    const std::lock_guard<std::mutex> guard(g_projectionGuard);
    const SessionState state = captureProjected(*l, guard).state;
    auto now = l->clock().micros();
    int64_t capturedAt = 0;
    for (int attempt = 0; attempt < 5; attempt++) {
        const int64_t before = monotonicMicros();
        now = l->clock().micros();
        const int64_t after = monotonicMicros();
        capturedAt = before + (after - before) / 2;
        if (after - before <= 20) break;
    }

    LinkSnapshot s;
    s.bpm       = state.tempo();
    s.beat      = state.beatAtTime(now, kLinkQuantum);
    s.peerCount = (int)l->numPeers();
    s.synced    = (s.peerCount > 0);
    const double phase = state.phaseAtTime(now, kLinkPhaseQuantumBeats);
    s.phaseValid          = true;
    s.beatPhaseMicroBeats = (int64_t)(phase * 1e6);
    s.quantumMicroBeats   = (int64_t)(kLinkPhaseQuantumBeats * 1e6);
    const double loopQuantum = g_loopPhaseQuantumBeats.load(std::memory_order_relaxed);
    const double captureQuantum = loopQuantum >= 1.0 ? loopQuantum : kLinkQuantum;
    s.loopPhaseMicroBeats = (int64_t)(state.phaseAtTime(now, captureQuantum) * 1e6);
    s.loopQuantumBeats    = captureQuantum;
    s.captureMicros       = capturedAt;
    s.isPlaying           = g_localTransportRunning.load(std::memory_order_relaxed);
    s.weOwnTempo          = g_weSetTempo.load(std::memory_order_relaxed);
    s.rebaseSeq           = g_rebaseSeq.load(std::memory_order_relaxed);
    s.playedLoopBeats     = playedLoopBeats(capturedAt);
    snapshot_.writeExclusive(s);
#endif
}

LinkSnapshot LinkBridge::audioRead() const {
    thread_local LinkSnapshot lastConsistent;
    snapshot_.tryRead(lastConsistent);
    return lastConsistent;
}

LinkSnapshot LinkBridge::clockRead() const {
    thread_local LinkSnapshot asked;
    const LinkSnapshot applied = audioRead();
    askedGrid_.tryRead(asked);
    return asked.phaseValid && asked.rebaseSeq == applied.rebaseSeq + 1 ? asked : applied;
}

void LinkBridge::imposeTempo(double bpm) {
#ifdef ALOOP_HAVE_LINK
    g_ownedBpm.store(bpm);
    g_weSetTempo.store(true);
    auto* l = linkOf(link_);
    if (!l) return;
    postTempoImpose(*l, bpm);
    publishSnapshot();
    signalWake();
#else
    (void)bpm;
#endif
}

void LinkBridge::republish() {
    publishSnapshot();
}

void LinkBridge::setLoopPhaseQuantumBeats(double beats) {
    g_loopPhaseQuantumBeats.store(beats >= 1.0 ? beats : 0.0, std::memory_order_relaxed);
}

void LinkBridge::requestPhaseImpose(double beat, int64_t atMonotonicMicros, double quantum) {
#ifdef ALOOP_HAVE_LINK
    if (linkOf(link_)) {
        LinkSnapshot asked = audioRead();
        if (g_weSetTempo.load(std::memory_order_relaxed)) asked.bpm = g_ownedBpm.load(std::memory_order_relaxed);
        asked.beat = beat;
        asked.captureMicros = atMonotonicMicros;
        asked.playedLoopBeats = quantum > 0.0 ? quantum : kLinkQuantum;
        asked.phaseValid = true;
        asked.rebaseSeq++;
        askedGrid_.writeExclusive(asked);
    }
#endif
    setLoopPhaseQuantumBeats(quantum > 0.0 ? quantum : kLinkQuantum);
    g_imposeBeat.store(beat, std::memory_order_relaxed);
    g_imposeQuantum.store(quantum > 0.0 ? quantum : kLinkQuantum, std::memory_order_relaxed);
    g_imposeAtMicros.store(atMonotonicMicros, std::memory_order_relaxed);
    g_havePhaseImpose.store(true, std::memory_order_release);
    wakeEventFd(gridWakeFd_.load(std::memory_order_acquire));
    signalWake();
}

void LinkBridge::resetTempoAuthority() {
    g_ownedBpm.store(0.0, std::memory_order_relaxed);
    g_weSetTempo.store(false, std::memory_order_relaxed);
}

LinkBridge::BeatNow LinkBridge::beatNow() const {
    BeatNow b;
#ifdef ALOOP_HAVE_LINK
    auto* l = linkOf(link_);
    if (!l) return b;
    const SessionState state = captureProjected(*l).state;
    const auto now = l->clock().micros();
    b.valid     = true;
    b.isPlaying = g_localTransportRunning.load(std::memory_order_relaxed);
    b.beat      = state.beatAtTime(now, kLinkQuantum);
    b.bpm       = state.tempo();
    b.peerCount = (int)l->numPeers();
    b.nowMicros = (int64_t)now.count();
#endif
    return b;
}

int64_t LinkBridge::microsAtBeat(double beat) const {
#ifdef ALOOP_HAVE_LINK
    auto* l = linkOf(link_);
    if (!l) return 0;
    const SessionState state = captureProjected(*l).state;
    return (int64_t)state.timeAtBeat(beat, kLinkQuantum).count();
#else
    (void)beat;
    return 0;
#endif
}

LinkBridge::BeatMark LinkBridge::beatMarkNow() const {
    BeatMark m;
#ifdef ALOOP_HAVE_LINK
    auto* l = linkOf(link_);
    if (!l) return m;
    const SessionState state = captureProjected(*l).state;
    const auto now = l->clock().micros();
    const double beat = state.beatAtTime(now, kLinkQuantum);
    const int64_t wholeBeat = (int64_t)std::floor(beat);
    const int64_t span = (int64_t)kLinkQuantum;
    m.valid = true;
    m.bpm = state.tempo();
    m.beat = beat;
    m.nowMicros = (int64_t)now.count();
    m.index = (int)(((wholeBeat % span) + span) % span);
    m.curBeatMicros = (int64_t)state.timeAtBeat((double)wholeBeat, kLinkQuantum).count();
    m.nextBeatMicros = (int64_t)state.timeAtBeat((double)(wholeBeat + 1), kLinkQuantum).count();
#endif
    return m;
}

void LinkBridge::setLocalTransportPlaying(bool playing) {
    const bool was = g_localTransportRunning.exchange(playing, std::memory_order_relaxed);
    if (was == playing) return;
    fprintf(stderr, "[link] local transport %s (not shared with peers)\n",
            playing ? "PLAYING" : "STOPPED");
}

}
