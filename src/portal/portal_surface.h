#ifndef ALOOP_PORTAL_SURFACE_H
#define ALOOP_PORTAL_SURFACE_H

#include "portal_frame.h"
#include "user_map.h"
#include "../dsp/spsc_ring.h"

#include <array>
#include <atomic>
#include <bitset>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <memory>

namespace aloop {

struct PortalControl {
    enum class Kind : uint8_t { Midi, Dial, ReleaseAll };
    Kind kind = Kind::Midi;
    uint8_t bytes[3] = {};
    uint16_t dial = 0;
};

class PortalSurface {
public:
    static constexpr int64_t kWatchLapseUs = 2000000;
    static constexpr int kApprovalNotes = 3;
    static constexpr int64_t kApprovalHoldUs = 3000000;

    static int64_t nowUs() {
        timespec ts{};
        clock_gettime(CLOCK_MONOTONIC, &ts);
        return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
    }

    void watch(bool monitorMidi) {
        if (!watched()) counted_.store(false, std::memory_order_release);
        watchedUntilUs_.store(nowUs() + kWatchLapseUs, std::memory_order_relaxed);
        monitor_.store(monitorMidi, std::memory_order_relaxed);
    }
    bool watched() const { return nowUs() < watchedUntilUs_.load(std::memory_order_relaxed); }

    bool attached() const { return attached_.load(std::memory_order_acquire); }
    void attach() { attached_.store(true, std::memory_order_release); }

    bool send(const PortalControl& c) { return controls_.push(c); }

    template <class OnControl>
    void drain(OnControl&& onControl) {
        PortalControl c;
        while (controls_.pop(c)) onControl(c);
    }

    void noteLed(int note, uint8_t velocity) {
        if (note >= 0 && note < kPortalLeds) led_[(size_t)note].store(velocity, std::memory_order_relaxed);
    }
    uint8_t led(int note) const { return led_[(size_t)note].load(std::memory_order_relaxed); }

    void publishDial(int dial, float value) { dial_[(size_t)dial].store((uint16_t)(clamp01(value) * 65535.0f + 0.5f), std::memory_order_relaxed); }
    uint16_t dial(int index) const { return dial_[(size_t)index].load(std::memory_order_relaxed); }
    void publishPage(PortalDialPage page, uint32_t flags, uint8_t controllers) {
        page_.store((uint8_t)page, std::memory_order_relaxed);
        flags_.store(flags, std::memory_order_relaxed);
        controllers_.store(controllers, std::memory_order_relaxed);
        counted_.store(true, std::memory_order_release);
    }
    bool controllersCounted() const { return counted_.load(std::memory_order_acquire); }
    void publishSurface(uint8_t profile, uint8_t page) {
        surface_.store(profile, std::memory_order_relaxed);
        surfacePage_.store(page, std::memory_order_relaxed);
    }
    uint8_t surface() const { return surface_.load(std::memory_order_relaxed); }
    uint8_t surfacePage() const { return surfacePage_.load(std::memory_order_relaxed); }

    void notePressed(uint8_t channel, uint8_t note, bool down) {
        if (channel > 1) return;
        std::atomic<uint8_t>& byte = pressed_[channel][(size_t)(note & 127) >> 3];
        const uint8_t bit = (uint8_t)(1u << (note & 7)), was = byte.load(std::memory_order_relaxed);
        byte.store((uint8_t)(down ? was | bit : was & ~bit), std::memory_order_relaxed);
    }
    void copyPressed(int channel, uint8_t (&to)[16]) const { for (size_t i = 0; i < 16; i++) to[i] = pressed_[(size_t)channel][i].load(std::memory_order_relaxed); }

    void publishHold(uint8_t hold, uint8_t dialsThere) {
        hold_.store(hold, std::memory_order_relaxed);
        holdDials_.store(dialsThere, std::memory_order_relaxed);
    }
    void handTurned(uint8_t dial) {
        turnedDial_.store(dial, std::memory_order_relaxed);
        handTurns_.fetch_add(1, std::memory_order_relaxed);
    }
    uint8_t turnedDial() const { return turnedDial_.load(std::memory_order_relaxed); }
    uint8_t handTurns() const { return handTurns_.load(std::memory_order_relaxed); }
    void publishTargets(uint32_t targets, bool stays) {
        targets_.store(targets, std::memory_order_relaxed);
        holdStays_.store(stays, std::memory_order_relaxed);
    }
    void publishShelf(uint8_t family, uint16_t placesThere, uint8_t sound, uint8_t kit) { shelf_.store((uint64_t)family | (uint64_t)sound << 8 | (uint64_t)kit << 16 | (uint64_t)placesThere << 32, std::memory_order_relaxed); }
    void publishSoundPlace(uint16_t place, uint8_t shape) { soundPlace_.store((uint32_t)place | (uint32_t)shape << 16, std::memory_order_relaxed); }
    uint32_t soundPlace() const { return soundPlace_.load(std::memory_order_relaxed); }
    void publishComing(uint32_t loops, uint8_t arrangement, uint8_t coming, uint8_t buildBarsX8) { coming_.store((uint64_t)loops | (uint64_t)arrangement << 32 | (uint64_t)coming << 40 | (uint64_t)buildBarsX8 << 48, std::memory_order_relaxed); }
    uint64_t coming() const { return coming_.load(std::memory_order_relaxed); }
    uint64_t shelf() const { return shelf_.load(std::memory_order_relaxed); }
    bool holdStays() const { return holdStays_.load(std::memory_order_relaxed); }
    uint32_t targets() const { return targets_.load(std::memory_order_relaxed); }
    void publishMovePoint(int dial, int point, float value) { move_[(size_t)dial][(size_t)point].store((uint8_t)(clamp01(value) * 255.0f + 0.5f), std::memory_order_relaxed); }
    void copyMove(int dial, uint8_t (&to)[kPortalMovePoints]) const { for (int p = 0; p < kPortalMovePoints; p++) to[p] = move_[(size_t)dial][(size_t)p].load(std::memory_order_relaxed); }
    void publishRest(int dial, float value) { rest_[(size_t)dial].store((uint16_t)(clamp01(value) * 65535.0f + 0.5f), std::memory_order_relaxed); }
    uint8_t hold() const { return hold_.load(std::memory_order_relaxed); }
    uint8_t holdDials() const { return holdDials_.load(std::memory_order_relaxed); }
    uint16_t rest(int index) const { return rest_[(size_t)index].load(std::memory_order_relaxed); }

    void publishMoves(uint8_t dials) { moves_.store(dials, std::memory_order_relaxed); }
    void publishSynthSound(int sound) { synthSound_.store(sound, std::memory_order_relaxed); }
    int synthSound() const { return synthSound_.load(std::memory_order_relaxed); }
    uint8_t dialsWithAMove() const { return moves_.load(std::memory_order_relaxed); }
    uint8_t dialPage() const { return page_.load(std::memory_order_relaxed); }
    uint32_t gridFlags() const { return flags_.load(std::memory_order_relaxed); }
    uint8_t controllers() const { return controllers_.load(std::memory_order_relaxed); }

    void askApproval(uint8_t serial, const uint8_t (&notes)[kApprovalNotes], uint32_t forMs, PortalApprover approver = PortalApprover::PageOrHand) {
        uint16_t cluster = 0;
        for (int i = 0; i < kApprovalNotes; i++) cluster |= (uint16_t)(1u << (notes[i] % 12));
        approvalCluster_.store(cluster, std::memory_order_relaxed);
        approvalUntilUs_.store(nowUs() + (int64_t)forMs * 1000, std::memory_order_relaxed);
        approver_.store((uint8_t)approver, std::memory_order_relaxed);
        approvalSerial_.store(serial, std::memory_order_relaxed);
        approval_.store((uint8_t)PortalApproval::Pending, std::memory_order_release);
    }
    void cancelApproval() { approval_.store((uint8_t)PortalApproval::None, std::memory_order_release); }
    PortalApproval approval() const {
        const PortalApproval a = (PortalApproval)approval_.load(std::memory_order_acquire);
        return a == PortalApproval::Pending && nowUs() >= approvalUntilUs_.load(std::memory_order_relaxed) ? PortalApproval::Expired : a;
    }
    uint8_t approvalSerial() const { return approvalSerial_.load(std::memory_order_relaxed); }

    void approvalSees(uint8_t type, uint8_t channel, uint8_t number, uint8_t velocity, uint8_t approvePad, PortalApprover from, int64_t atUs = nowUs()) {
        const bool pressed = type == 0x90 && velocity > 0;
        const bool released = type == 0x80 || (type == 0x90 && velocity == 0);
        if (!pressed && !released) {
            if (type == 0xB0 || type == 0xE0) holding_ = Holding{};
            return;
        }
        if (channel < 2) down_[channel].set(number & 127, pressed);
        if (released) {
            const bool ofTheHold = channel == holding_.channel && channel < 2 && holding_.keys.test(number & 127);
            if (!ofTheHold) return;
            if (held(atUs) && mayApprove(from)) approval_.store((uint8_t)PortalApproval::Approved, std::memory_order_release);
            holding_ = Holding{};
            return;
        }
        holding_ = Holding{};
        if (approval() != PortalApproval::Pending || !mayApprove(from)) return;
        const bool padAlone = channel == 0 && number == approvePad && down_[0].count() == 1 && down_[1].none();
        if (!padAlone && !(channel == 1 && down_[0].none() && isTheCluster(down_[1]))) return;
        holding_ = Holding{ down_[channel], channel, approvalSerial_.load(std::memory_order_relaxed), from, atUs };
    }

    bool approvalArmed(int64_t atUs = nowUs()) const { return held(atUs); }

    void reloadMap(const char* path = kUserMapPath) {
        std::shared_ptr<const UserMap> fresh = std::make_shared<const UserMap>(UserMap::load(path));
        fprintf(stderr, "[portal] %zu learned control(s) in %s\n", fresh->size(), path);
        std::atomic_store(&map_, fresh);
        mapSerial_.fetch_add(1, std::memory_order_release);
    }

    template <class Msg, class MapByProfile>
    int mapInput(int source, const char* controller, const Msg& in, Msg* out, MapByProfile&& mapByProfile) {
        const int mapped = userMapped(source, controller, in, out);
        const int count = mapped >= 0 ? mapped : mapByProfile();
        if (monitor_.load(std::memory_order_relaxed) && watched()) {
            PortalMidiEvent e{};
            e.atUs = nowUs();
            e.source = (uint8_t)source;
            e.mapped = mapped >= 0 ? 2 : count > 0 ? 1 : 0;
            e.in[0] = (uint8_t)(in.type | in.channel); e.in[1] = in.d1; e.in[2] = in.d2;
            if (count > 0) { e.out[0] = (uint8_t)(out[0].type | out[0].channel); e.out[1] = out[0].d1; e.out[2] = out[0].d2; }
            snprintf(e.controller, sizeof e.controller, "%s", controller);
            events_.push(e);
        }
        return count;
    }

    bool takeEvent(PortalMidiEvent& e) { return events_.pop(e); }

private:
    static constexpr int kSources = 32;

    struct Held { uint8_t type = 0, channel = 0, number = 0; bool active = false, ignored = false; };

    struct Holding { std::bitset<128> keys; uint8_t channel = 0xFF, serial = 0; PortalApprover from = PortalApprover::Hand; int64_t sinceUs = 0; };

    bool mayApprove(PortalApprover from) const { return from == PortalApprover::Hand || approver_.load(std::memory_order_relaxed) != (uint8_t)PortalApprover::Hand; }
    bool held(int64_t atUs) const {
        return holding_.keys.any() && holding_.serial == approvalSerial_.load(std::memory_order_relaxed) && atUs - holding_.sinceUs >= kApprovalHoldUs
            && approval() == PortalApproval::Pending && mayApprove(holding_.from);
    }
    bool isTheCluster(const std::bitset<128>& keys) const {
        uint16_t classes = 0;
        for (size_t note = 0; note < keys.size(); note++)
            if (keys.test(note)) classes |= (uint16_t)(1u << (note % 12));
        return keys.count() == kApprovalNotes && classes == approvalCluster_.load(std::memory_order_relaxed);
    }

    static float clamp01(float v) { return v < 0.0f ? 0.0f : v > 1.0f ? 1.0f : v; }

    template <class Msg>
    int userMapped(int source, const char* controller, const Msg& in, Msg* out) {
        const uint32_t serial = mapSerial_.load(std::memory_order_acquire);
        if (serial != mapSeen_) { mapSeen_ = serial; current_ = std::atomic_load(&map_); }
        const bool note = in.type == 0x90 || in.type == 0x80;
        if (!note && in.type != 0xB0) return -1;
        const bool pressed = in.type == 0x90 && in.d2 > 0;
        Held* held = note && source >= 0 && source < kSources ? &held_[(size_t)source][in.channel & 15][in.d1 & 127] : nullptr;
        if (held && !pressed) {
            if (!held->active) return -1;
            held->active = false;
            if (held->ignored) return 0;
            out[0] = Msg{ (uint8_t)(held->type == 0x90 ? 0x80 : 0xB0), held->channel, held->number, 0 };
            return 1;
        }
        if (held) *held = Held{};
        if (!current_ || current_->empty()) return -1;
        const UserMapRow* row = current_->find(controller, note ? 0x90 : 0xB0, in.channel & 15, in.d1);
        if (!row) return -1;
        if (held) *held = Held{ row->outType, row->outChannel, row->outNumber, true, row->mode == UserMapMode::Ignore };
        if (row->mode == UserMapMode::Ignore) return 0;
        if (note) {
            out[0] = row->outType == 0x90 ? Msg{ 0x90, row->outChannel, row->outNumber, in.d2 } : Msg{ 0xB0, row->outChannel, row->outNumber, 127 };
            return 1;
        }
        if (row->outType == 0x90) {
            const bool on = in.d2 >= 64;
            out[0] = Msg{ (uint8_t)(on ? 0x90 : 0x80), row->outChannel, row->outNumber, (uint8_t)(on ? 127 : 0) };
            return 1;
        }
        out[0] = Msg{ 0xB0, row->outChannel, row->outNumber, turned(*row, in.d2) };
        return 1;
    }

    uint8_t turned(const UserMapRow& row, uint8_t value) {
        int delta = 0;
        switch (row.mode) {
            case UserMapMode::Relative2s: delta = value < 64 ? value : (int)value - 128; break;
            case UserMapMode::RelativeSigned: delta = value < 64 ? value : -((int)value - 64); break;
            case UserMapMode::RelativeOffset: delta = (int)value - 64; break;
            default: return value;
        }
        uint8_t& at = turned_[row.outNumber & 127];
        const int next = (int)at + delta;
        at = (uint8_t)(next < 0 ? 0 : next > 127 ? 127 : next);
        return at;
    }

    std::atomic<int64_t> watchedUntilUs_{0};
    std::atomic<bool> monitor_{false};
    std::atomic<bool> attached_{false};
    SpscRing<PortalControl, 1024> controls_;
    SpscRing<PortalMidiEvent, 256> events_;
    std::array<std::atomic<uint8_t>, kPortalLeds> led_{};
    std::array<std::atomic<uint16_t>, kPortalDials> dial_{};
    std::atomic<uint8_t> page_{0};
    std::atomic<uint8_t> moves_{0};
    std::atomic<int> synthSound_{-1};
    std::atomic<uint8_t> surface_{kPortalNoSurface};
    std::atomic<uint8_t> surfacePage_{0};
    std::array<std::array<std::atomic<uint8_t>, 16>, 2> pressed_{};
    std::atomic<uint8_t> hold_{kPortalNoHold};
    std::atomic<uint8_t> holdDials_{0};
    std::array<std::atomic<uint16_t>, kPortalDials> rest_{};
    std::atomic<uint8_t> turnedDial_{0};
    std::atomic<uint8_t> handTurns_{0};
    std::atomic<uint32_t> targets_{0};
    std::atomic<bool> holdStays_{false};
    std::atomic<uint64_t> shelf_{0xFFFFFFu};
    std::atomic<uint32_t> soundPlace_{kPortalNoPlace};
    std::atomic<uint64_t> coming_{(uint64_t)kPortalNoArrangement << 32};
    std::array<std::array<std::atomic<uint8_t>, kPortalMovePoints>, kPortalDials> move_{};
    std::atomic<uint32_t> flags_{0};
    std::atomic<uint8_t> controllers_{0};
    std::atomic<bool> counted_{false};
    std::atomic<uint16_t> approvalCluster_{0};
    std::atomic<int64_t> approvalUntilUs_{0};
    std::atomic<uint8_t> approvalSerial_{0};
    std::atomic<uint8_t> approver_{(uint8_t)PortalApprover::PageOrHand};
    std::atomic<uint8_t> approval_{(uint8_t)PortalApproval::None};
    std::shared_ptr<const UserMap> map_;
    std::atomic<uint32_t> mapSerial_{0};

    uint32_t mapSeen_ = 0;
    std::shared_ptr<const UserMap> current_;
    std::array<std::bitset<128>, 2> down_{};
    Holding holding_{};
    std::array<std::array<std::array<Held, 128>, 16>, kSources> held_{};
    std::array<uint8_t, 128> turned_ = [] { std::array<uint8_t, 128> t{}; t.fill(64); return t; }();
};

inline PortalSurface& portalSurface() {
    static PortalSurface surface;
    return surface;
}

}

#endif
