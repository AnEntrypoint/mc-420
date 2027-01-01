#ifndef ALOOP_PORTAL_HOOK_H
#define ALOOP_PORTAL_HOOK_H

#include "portal_frame.h"
#include "portal_surface.h"
#include "../control/ble_requests.h"
#include "../control/key_harmony.h"
#include "../control/remote_midi.h"
#include "../control/self_test.h"
#include "../control/volume_effects.h"
#include "../dsp/audio_thread.h"
#include "../dsp/synth_sounds.h"
#include "../link/link_bridge.h"

#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

#include <cerrno>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <utility>

namespace aloop {

BleMidiStatus bleMidiStatus();

class PortalTooLoud {
public:
    static constexpr int64_t kStaysUs = 500000;
    bool shows(int64_t nowUs, uint64_t clippedSamples) {
        const bool wasWatched = lookedAtUs_ != 0 && nowUs - lookedAtUs_ < kStaysUs;
        if (wasWatched && clippedSamples > clipped_) untilUs_ = nowUs + kStaysUs;
        clipped_ = clippedSamples;
        lookedAtUs_ = nowUs;
        return nowUs < untilUs_;
    }

private:
    uint64_t clipped_ = 0;
    int64_t lookedAtUs_ = 0;
    int64_t untilUs_ = 0;
};

inline uint8_t portalLevel(float peak) {
    constexpr float kFloorDb = -60.0f;
    if (!(peak > 0.001f)) return 0;
    const float db = 20.0f * std::log10(peak);
    const float unit = (db - kFloorDb) / -kFloorDb;
    return (uint8_t)std::lround(255.0f * (unit < 0.0f ? 0.0f : unit > 1.0f ? 1.0f : unit));
}

inline uint8_t portalUnit(float v) { return (uint8_t)std::lround(255.0f * (v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v)); }

inline double portalWrapped(double v, double length) {
    const double r = std::fmod(v, length);
    return r < 0.0 ? r + length : r;
}

class PortalHook {
public:
    void readFrom(const AudioThread* audio, const LinkBridge* link, int sampleRate) {
        audio_ = audio;
        link_ = link;
        sampleRate_ = sampleRate;
    }
    void start(const AudioThread* audio, const LinkBridge* link, int sampleRate, std::function<void(int64_t)> setClockLeadUs,
               const std::string& path = kPortalSocketPath) {
        readFrom(audio, link, sampleRate);
        setClockLeadUs_ = std::move(setClockLeadUs);
        path_ = path;
        sockaddr_un at{};
        at.sun_family = AF_UNIX;
        if (path.size() >= sizeof at.sun_path) return;
        std::memcpy(at.sun_path, path.c_str(), path.size() + 1);
        fd_ = socket(AF_UNIX, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd_ < 0) return;
        mkdir(path.substr(0, path.rfind('/')).c_str(), 0755);
        unlink(path.c_str());
        if (bind(fd_, (sockaddr*)&at, sizeof at) != 0 || chmod(path.c_str(), 0600) != 0) {
            fprintf(stderr, "[portal] no socket at %s (%s): the browser portal stays read-less\n", path.c_str(), strerror(errno));
            close(fd_);
            fd_ = -1;
            return;
        }
        portalSurface().reloadMap();
        fprintf(stderr, "[portal] answering the browser portal at %s\n", path.c_str());
    }

    void stop() {
        if (fd_ < 0) return;
        close(fd_);
        unlink(path_.c_str());
        fd_ = -1;
    }

    int fd() const { return fd_; }

    void serve() {
        for (int i = 0; i < kRequestsPerWake; i++) {
            uint8_t request[512];
            sockaddr_un from{};
            socklen_t fromLen = sizeof from;
            const ssize_t got = recvfrom(fd_, request, sizeof request, 0, (sockaddr*)&from, &fromLen);
            if (got <= 0) return;
            answer(request, (size_t)got, from, fromLen);
        }
    }

    void inputLevelsAre(std::function<float(int)> get, std::function<void(int, float)> set) {
        inputLevel_ = std::move(get);
        setInputLevel_ = std::move(set);
    }

    void countersAre(std::function<std::string()> say) { counters_ = std::move(say); }

    PortalFrame frame() const {
        PortalFrame f{};
        f.magic = kPortalMagic;
        f.version = kPortalVersion;
        f.size = sizeof f;
        f.nowUs = PortalSurface::nowUs();
        const AudioThread::Telemetry t = audio_ ? audio_->snapshotTelemetryWithoutBeatMark() : AudioThread::Telemetry{};
        fillTimeline(f, t);
        fillStatus(f, t);
        fillSurface(f);
        for (int lp = 0; lp < kPortalLoopers; lp++) fillLooper(f, t, lp);
        return f;
    }

private:
    static constexpr int kRequestsPerWake = 32;

    void answer(const uint8_t* bytes, size_t size, const sockaddr_un& from, socklen_t fromLen) {
        PortalSurface& surface = portalSurface();
        switch ((PortalOp)bytes[0]) {
            case PortalOp::Frame: {
                const bool unwatched = !surface.watched();
                surface.watch(size > 1 && bytes[1]);
                if (unwatched) wakeSurface();
                const PortalFrame f = frame();
                std::memcpy(reply_, &f, sizeof f);
                size_t at = sizeof f + 1, count = 0;
                PortalMidiEvent e;
                while (count < kPortalMaxEvents && surface.takeEvent(e)) {
                    std::memcpy(reply_ + at, &e, sizeof e);
                    at += sizeof e;
                    count++;
                }
                reply_[sizeof f] = (uint8_t)count;
                sendto(fd_, reply_, at, 0, (const sockaddr*)&from, fromLen);
                return;
            }
            case PortalOp::Midi:
                for (size_t i = 1; i + 3 <= size; i += 3) sendMidi(bytes + i);
                wakeSurface();
                return;
            case PortalOp::Dial: {
                if (size < 4) return;
                if (const int input = bytes[1] - kPortalFirstInputDial; input >= 0 && input < kPortalInputs) {
                    if (setInputLevel_) setInputLevel_(input, (float)(bytes[2] | bytes[3] << 8) / 65535.0f);
                    return;
                }
                if (bytes[1] >= kPortalDials) return;
                PortalControl c;
                c.kind = PortalControl::Kind::Dial;
                c.bytes[0] = bytes[1];
                c.dial = (uint16_t)(bytes[2] | bytes[3] << 8);
                if (surface.attached()) surface.send(c);
                wakeSurface();
                return;
            }
            case PortalOp::ReleaseAll: {
                PortalControl c;
                c.kind = PortalControl::Kind::ReleaseAll;
                if (surface.attached()) surface.send(c);
                wakeSurface();
                return;
            }
            case PortalOp::AskApproval: {
                if (size < 2 + PortalSurface::kApprovalNotes + 4) return;
                uint8_t notes[PortalSurface::kApprovalNotes];
                std::memcpy(notes, bytes + 2, sizeof notes);
                uint32_t forMs = 0;
                std::memcpy(&forMs, bytes + 2 + sizeof notes, sizeof forMs);
                const size_t approverAt = 2 + sizeof notes + sizeof forMs;
                const bool handOnly = size > approverAt && bytes[approverAt] == (uint8_t)PortalApprover::Hand;
                surface.askApproval(bytes[1], notes, forMs, handOnly ? PortalApprover::Hand : PortalApprover::PageOrHand);
                wakeSurface();
                return;
            }
            case PortalOp::CancelApproval: surface.cancelApproval(); wakeSurface(); return;
            case PortalOp::ReloadMap: surface.reloadMap(); return;
            case PortalOp::ClockLead: {
                int32_t us = 0;
                if (size < 1 + sizeof us || !setClockLeadUs_) return;
                std::memcpy(&us, bytes + 1, sizeof us);
                setClockLeadUs_(us);
                return;
            }
            case PortalOp::Bluetooth: askBluetooth(bytes + 1, size - 1); return;
            case PortalOp::Keyboards: {
                const BleMidiStatus s = bleMidiStatus();
                list(PortalOp::Keyboards, s.keyboards, s.bonds < kMaxBleBonds ? s.bonds : (size_t)kMaxBleBonds, from, fromLen);
                return;
            }
            case PortalOp::Nearby: {
                const BleMidiStatus s = bleMidiStatus();
                list(PortalOp::Nearby, s.nearby, s.nearbyCount, from, fromLen);
                return;
            }
            case PortalOp::SelfTest:
                if (size > 1) askSelfTest((PortalSelfTest)bytes[1]);
                sayText(PortalOp::SelfTest, selfTest().says(), from, fromLen);
                return;
            case PortalOp::Counters: sayText(PortalOp::Counters, counters_ ? counters_() : "{\"counters\":[]}", from, fromLen); return;
        }
    }

    void list(PortalOp op, const BleKeyboard* all, size_t count, const sockaddr_un& from, socklen_t fromLen) {
        reply_[0] = (uint8_t)op;
        for (size_t i = 0; i < count; i++) {
            PortalKeyboard k{};
            std::memcpy(k.address, all[i].address, sizeof k.address);
            k.addressType = all[i].addressType;
            k.connected = all[i].connected;
            snprintf(k.name, sizeof k.name, "%s", plainName(all[i].name).c_str());
            std::memcpy(reply_ + 1 + i * sizeof k, &k, sizeof k);
        }
        sendto(fd_, reply_, 1 + count * sizeof(PortalKeyboard), 0, (const sockaddr*)&from, fromLen);
    }

    void sayText(PortalOp op, const std::string& text, const sockaddr_un& to, socklen_t toLen) {
        const std::string whole = (char)op + text;
        sendto(fd_, whole.data(), whole.size(), 0, (const sockaddr*)&to, toLen);
    }

    static void askSelfTest(PortalSelfTest what) {
        switch (what) {
            case PortalSelfTest::Look: return;
            case PortalSelfTest::Start: selfTest().askToStart(); break;
            case PortalSelfTest::Stop: selfTest().askToStop(); break;
            case PortalSelfTest::Yes: selfTest().answer(true); break;
            case PortalSelfTest::No: selfTest().answer(false); break;
        }
        wakeSurface();
    }

    static void askBluetooth(const uint8_t* bytes, size_t size) {
        if (!size) return;
        switch ((PortalBluetooth)bytes[0]) {
            case PortalBluetooth::Pair: bleRequests().requestPairing(); return;
            case PortalBluetooth::Cancel: bleRequests().cancelPairing(); return;
            case PortalBluetooth::Passkey: {
                uint32_t digits = 0;
                if (size < 1 + sizeof digits) return;
                std::memcpy(&digits, bytes + 1, sizeof digits);
                bleRequests().enterPasskey(digits);
                return;
            }
            case PortalBluetooth::Choose:
            case PortalBluetooth::Forget: {
                BleKeyboard k;
                if (size < 1 + 1 + sizeof k.address) return;
                k.addressType = bytes[1];
                std::memcpy(k.address, bytes + 2, sizeof k.address);
                if ((PortalBluetooth)bytes[0] == PortalBluetooth::Forget) bleRequests().forget(k);
                else bleRequests().choose(k);
                return;
            }
        }
    }

    static void sendMidi(const uint8_t* bytes) {
        PortalSurface& surface = portalSurface();
        if (!surface.attached()) { remoteMidiQueue().push(bytes, 3); return; }
        PortalControl c;
        std::memcpy(c.bytes, bytes, 3);
        surface.send(c);
    }

    static void wakeSurface() { remoteMidiQueue().push(nullptr, 0); }

    void fillTimeline(PortalFrame& f, const AudioThread::Telemetry& t) const {
        const double beatLen = t.recordedBeats > 0.0f && t.masterLenSamples > 0.0f ? (double)t.masterLenSamples / t.recordedBeats : 0.0;
        const LinkSnapshot link = link_ ? link_->audioRead() : LinkSnapshot{};
        const double phraseBeat = beatLen > 0.0 ? t.masterPhaseSamples / beatLen : 0.0;
        if (link.phaseValid && link.bpm > 1.0) {
            f.flags |= kPortalTimelineValid;
            f.anchorUs = link.captureMicros;
            f.anchorBeat = link.beat;
            f.bpm = link.bpm;
        } else if (beatLen > 0.0 && t.blockOutputUs > 0.0) {
            f.flags |= kPortalTimelineValid;
            f.anchorUs = (int64_t)t.blockOutputUs;
            f.anchorBeat = phraseBeat;
            f.bpm = 60.0 * sampleRate_ / beatLen;
        }
        f.outputLatencyUs = (float)t.outputLatencyUs;
        if (!(f.flags & kPortalTimelineValid) || beatLen <= 0.0 || t.blockOutputUs <= 0.0) return;
        f.flags |= kPortalPhraseValid;
        f.phraseBeats = t.recordedBeats;
        const double beatAtOutput = f.anchorBeat + (t.blockOutputUs - (double)f.anchorUs) * f.bpm / 60e6;
        f.phraseStartBeat = portalWrapped(beatAtOutput - phraseBeat, t.recordedBeats);
    }

    void fillStatus(PortalFrame& f, const AudioThread::Telemetry& t) const {
        auto flag = [&f](bool on, uint32_t bit) { if (on) f.flags |= bit; };
        flag(t.linkSynced, kPortalLinkSynced);
        flag(t.usbRecording, kPortalUsbRecording);
        flag(t.granulatorOn, kPortalGranulator);
        flag(t.synthReady, kPortalSynthReady);
        flag(t.synthEngaged, kPortalSynthEngaged);
        flag(t.sustainCmd > 0.5f, kPortalSustainLatch);
        flag(t.glitchEngaged, kPortalGlitch);
        flag(t.inputRecordable[0] > 0.5f, kPortalInput1Records);
        flag(t.inputRecordable[1] > 0.5f, kPortalInput2Records);
        flag(t.quantAllBeats > 0.5f, kPortalQuantAll);
        flag(t.patternNotes > 0 || t.patternPoints > 0, kPortalPatternExists);
        flag(t.patternStopped, kPortalPatternStopped);
        flag(t.keysMultimode > 0.5f, kPortalKeysMulti);
        flag(t.poolLocked, kPortalPoolLocked);
        flag(tooLoud_.shows(f.nowUs, t.masterWouldClipSamples), kPortalTooLoud);
        f.xruns = (uint32_t)t.xruns;
        f.skippedFrames = (uint32_t)t.skippedFrames;
        f.poolExhausted = (uint32_t)t.poolExhausted;
        f.roundTripSamples = (uint16_t)std::lround(t.servoRoundTripSamples > 0.0f ? t.servoRoundTripSamples : t.alsaRoundTripSamples);
        f.sampleRateDiv100 = (uint16_t)(sampleRate_ / 100);
        for (int i = 0; i < 4; i++) f.coreBusy[i] = (uint8_t)std::lround(t.coreBusyPct[i] < 0.0f ? 0.0f : t.coreBusyPct[i] > 255.0f ? 255.0f : t.coreBusyPct[i]);
        f.inPeak = portalLevel(t.inPeak);
        for (int c = 0; c < kPortalInputs; c++) {
            f.inputPeak[c] = portalLevel(t.inputPeak[c]);
            f.inputDial[c] = (uint16_t)std::lround((inputLevel_ ? inputLevel_(c) : t.inputLevel[c]) * 65535.0f);
        }
        f.outPeak = portalLevel(t.outPeak);
        f.masterPeak = portalLevel(t.masterPeak);
        f.poolFree = t.poolChunks ? (uint8_t)(100.0 * t.poolFreeChunks / t.poolChunks) : 100;
        f.linkPeers = (uint8_t)t.linkPeers;
        f.saveState = (uint8_t)t.save.state;
        f.savePercent = (uint8_t)(t.save.permille / 10);
        f.playMode = (uint8_t)t.playMode;
        f.shuffleMode = (uint8_t)t.shuffleMode;
        f.gateMode = (uint8_t)(volumeEffects().liveIsOn() ? 1 : 0);
        f.fxBank = (uint8_t)t.fxBank;
        f.synthVoices = (uint8_t)t.synthVoices;
        f.synthLoad = portalUnit(t.synthLoad);
        f.patternNotes = (uint8_t)(t.patternNotes > 255 ? 255 : t.patternNotes);
        const HarmonyNames keys = harmonyNames((int)t.keyHarmony);
        snprintf(f.keyScale, sizeof f.keyScale, "%s", keys.scale);
        snprintf(f.keyChord, sizeof f.keyChord, "%s", keys.chord);
    }

    void fillSurface(PortalFrame& f) const {
        const PortalSurface& s = portalSurface();
        f.flags |= s.gridFlags();
        f.dialPage = s.dialPage();
        f.dialsWithAMove = s.dialsWithAMove();
        if (s.controllersCounted()) f.flags |= kPortalControllersCounted;
        f.controllers = s.controllers();
        f.surface = s.surface();
        f.surfacePage = s.surfacePage();
        s.copyPressed(0, f.heldPads);
        s.copyPressed(1, f.heldKeys);
        f.held = s.hold();
        f.heldDials = s.holdDials();
        f.turnedDial = s.turnedDial();
        f.handTurns = s.handTurns();
        f.heldTargets = s.targets();
        f.holdStays = s.holdStays();
        const uint64_t shelf = s.shelf();
        f.shelfFamily = (uint8_t)shelf;
        f.chosenSound = (uint8_t)(shelf >> 8);
        f.chosenKit = (uint8_t)(shelf >> 16);
        f.shelfPlaces = (uint16_t)(shelf >> 32);
        const uint32_t soundPlace = s.soundPlace();
        f.chosenPlace = (uint16_t)soundPlace;
        f.soundShape = (uint8_t)(soundPlace >> 16);
        const uint64_t coming = s.coming();
        f.loopsToTurn = (uint32_t)coming;
        f.arrangementToCome = (uint8_t)(coming >> 32);
        f.coming = (uint8_t)(coming >> 40);
        f.buildBarsX8 = (uint8_t)(coming >> 48);
        const int synthSound = s.synthSound();
        int count = 0;
        const synthpatch::Sound* const all = synthpatch::sounds(count);
        const bool hasSynth = synthSound >= 0 && synthSound < count;
        if (hasSynth) {
            snprintf(f.synthSound, sizeof f.synthSound, "%s", all[synthSound].name);
            snprintf(f.synthFamily, sizeof f.synthFamily, "%s", kSoundFamilyNames[kPlaceOfSound[(size_t)synthSound] / kSoundPlacesInAFamily]);
        }
        const int layer = f.dialPage == (uint8_t)PortalDialPage::SynthShift ? 1 : 0;
        for (int i = 0; i < kPortalDials; i++) {
            const int dial = hasSynth ? synthpatch::knobDialAt(layer, synthSound, i) : synthpatch::kDialOfLayer[layer][i];
            snprintf(f.synthDial[i], sizeof f.synthDial[i], "%s", synthpatch::Patch::dialName(dial));
            const SweetTravel travel = synthpatch::travelAt(layer, hasSynth ? synthSound : -1, i);
            if (travel.from > 0.0f) f.sweetFrom |= (uint8_t)(1u << i);
            if (travel.to < 1.0f) f.sweetTo |= (uint8_t)(1u << i);
        }
        for (int i = 0; i < kPortalDials; i++) {
            f.dialRest[i] = s.rest(i);
            s.copyMove(i, f.move[i]);
        }
        f.approval = (uint8_t)s.approval();
        f.approvalSerial = s.approvalSerial();
        const BleMidiStatus ble = bleMidiStatus();
        f.bleRadio = (uint8_t)ble.radio;
        f.blePairing = (uint8_t)ble.pairing;
        f.bleLinks = ble.links;
        snprintf(f.bleName, sizeof f.bleName, "%.*s", (int)sizeof f.bleName - 1, ble.name);
        for (int i = 0; i < kPortalDials; i++) f.dial[i] = s.dial(i);
        for (int n = 0; n < kPortalLeds; n++) f.led[n] = s.led(n);
    }

    void fillLooper(PortalFrame& f, const AudioThread::Telemetry& t, int lp) const {
        PortalLooper& o = f.looper[lp];
        o.level = portalLevel(t.looperLevel[lp]);
        o.volume = portalUnit(t.looperVol[lp]);
        o.state = (uint8_t)((t.looperRec[lp] ? kPortalLoopRecording : 0) | (t.looperPlay[lp] ? kPortalLoopPlaying : 0) | (t.looperHasContent[lp] ? kPortalLoopContent : 0));
        const double beatLen = t.recordedBeats > 0.0f && t.masterLenSamples > 0.0f ? (double)t.masterLenSamples / t.recordedBeats : 0.0;
        if (!t.looperHasContent[lp] || beatLen <= 0.0 || t.looperWrapLen[lp] <= 0.0f || !(f.flags & kPortalPhraseValid)) return;
        const double loopBeats = t.looperWrapLen[lp] / beatLen;
        o.beatsX64 = (uint16_t)std::lround(loopBeats * 64.0 > 65535.0 ? 65535.0 : loopBeats * 64.0);
        const double beatAtOutput = f.anchorBeat + (t.blockOutputUs - (double)f.anchorUs) * f.bpm / 60e6;
        o.phaseStartX64 = (uint16_t)std::lround(portalWrapped(beatAtOutput - t.looperReadPos[lp] / beatLen, loopBeats) * 64.0);
    }

    const AudioThread* audio_ = nullptr;
    const LinkBridge* link_ = nullptr;
    int sampleRate_ = 48000;
    mutable PortalTooLoud tooLoud_;
    std::function<void(int64_t)> setClockLeadUs_;
    std::function<float(int)> inputLevel_;
    std::function<void(int, float)> setInputLevel_;
    std::function<std::string()> counters_;
    std::string path_;
    int fd_ = -1;
    uint8_t reply_[kPortalDatagramMax];
};

}

#endif
