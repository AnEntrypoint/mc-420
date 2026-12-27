#ifndef ALOOP_TEST_RANDOM_PLAYER_MUSICIAN_H
#define ALOOP_TEST_RANDOM_PLAYER_MUSICIAN_H

#include "session.h"

#include "apc_grid.h"
#include "controller_profile.h"

#include <array>
#include <random>

class Musician {
public:
    Musician(uint32_t seed, int seconds) : m_random(seed), m_ends((int64_t)seconds * 1000000) { m_secondController = chance(50); }

    Session plays() {
        std::array<int64_t, 2> hand{ 100000, 100000 + ms(0, 9) };
        int64_t nextRest = ms(6000, 20000);
        int64_t nextPulled = ms(10000, 90000);
        while (std::min(hand[0], hand[1]) < m_ends) {
            int64_t& t = hand[0] <= hand[1] ? hand[0] : hand[1];
            m_hand = m_secondController && chance(20) ? 1 : 0;
            if (t >= nextPulled) {
                m_played.push_back({ t, { chance(70) ? kUnplugs : kAllLetGo, (uint8_t)((m_secondController && chance(50) ? 1 : 0) << 4), 0, 0 } });
                nextPulled = t + ms(10000, 90000);
            }
            if (t >= nextRest) {
                hand[0] = hand[1] = std::max(hand[0], hand[1]) + ms(2000, 3500);
                if (chance(40)) hand[0] = clearsAndTakesItBack(hand[0]);
                hand[1] = hand[0] + ms(0, 9);
                nextRest = hand[0] + ms(6000, 25000);
                continue;
            }
            t = gesture(t) + (chance(30) ? ms(0, 15) : chance(70) ? ms(30, 400) : ms(400, 2500));
            if (chance(25)) hand[0] = hand[1] = std::max(hand[0], hand[1]) + ms(0, 6);
        }
        inOrder(m_played);
        return m_played;
    }

private:
    std::mt19937 m_random;
    int64_t m_ends;
    Session m_played;
    std::array<int64_t, 16 * kHands * 128> m_busyUntil{};
    bool m_secondController = false;
    int m_hand = 0;

    int among(int count) { return (int)(m_random() % (uint32_t)count); }
    bool chance(int percent) { return among(100) < percent; }
    int64_t ms(int from, int to) { return (int64_t)(from + among(to - from + 1)) * 1000 + among(1000); }
    template <size_t N> int one(const int (&of)[N]) { return of[among((int)N)]; }
    int loopPad() { return aloop::kApcLooperNote(chance(70) ? among(4) : among(aloop::kLooperCount)); }

    void message(int64_t at, uint8_t type, uint8_t channel, int d1, int d2) { m_played.push_back({ at, { type, (uint8_t)(channel | m_hand << 4), (uint8_t)d1, (uint8_t)d2 } }); }
    int64_t holds(int64_t at, int note, int64_t lasts, uint8_t channel = aloop::kApcPadChannel) {
        int64_t& busy = m_busyUntil[(size_t)((channel | m_hand << 4) << 7 | note)];
        if (at <= busy) return at;
        message(at, aloop::kNoteOn, channel, note, 1 + among(127));
        message(at + lasts, aloop::kNoteOff, channel, note, 0);
        busy = at + lasts;
        return at + lasts;
    }
    int64_t taps(int64_t at, int note) { return holds(at, note, ms(15, 140)); }

    int64_t turns(int64_t at) {
        const int dial = 48 + among(8);
        int value = among(128);
        const int towards = chance(50) ? 1 : -1, steps = 1 + among(40);
        for (int i = 0; i < steps; i++) {
            message(at, aloop::kControlChange, aloop::kApcPadChannel, dial, value);
            value = std::clamp(value + towards * (1 + among(6)), 0, 127);
            at += ms(1, 25);
        }
        return at;
    }

    int64_t clearsAndTakesItBack(int64_t at) {
        at = taps(at, aloop::kApcBtnPlay) + ms(50, 3000);
        const int64_t shiftDown = at;
        at = taps(at + ms(10, 300), aloop::kApcBtnPlay);
        holds(shiftDown, aloop::kApcBtnShift, at - shiftDown + ms(1, 200));
        return at + ms(700, 2500);
    }

    int64_t gesture(int64_t at) {
        static constexpr int kHeldButtons[] = { 64, 66, 7, 70, 71, 82, 83, 84, 85, 86, 98, 67, 68, 69, 6, 65, 81 };
        static constexpr int kTappedButtons[] = { 6, 7, 15, 23, 31, 39, 14, 22, 64, 65, 66, 67, 68, 69, 81, 91, 93, 0, 1, 8, 9, 16, 17 };
        const int kind = among(100);
        if (kind < 18) return records(at);
        if (kind < 34) return taps(at, loopPad());
        if (kind < 42) return stutters(at, chance(60) ? loopPad() : one(kTappedButtons));
        if (kind < 56) return within(at, loopPad(), chance(25) ? ms(1500, 2700) : ms(80, 1500));
        if (kind < 74) return within(at, one(kHeldButtons), chance(25) ? ms(10, 90) : ms(100, 3000));
        if (kind < 82) return turns(at);
        if (kind < 92) return plays(at);
        if (kind < 99) return taps(at, one(kTappedButtons));
        return taps(at, aloop::kApcBtnPlay);
    }
    int64_t records(int64_t at) {
        const int pad = loopPad();
        at = taps(at, pad) + ms(150, 5000);
        return taps(at, chance(85) ? pad : loopPad());
    }
    int64_t stutters(int64_t at, int pad) {
        for (int left = 2 + among(6); left > 0; left--) at = holds(at, pad, ms(5, 60)) + ms(5, 90);
        return at;
    }
    int64_t plays(int64_t at) {
        for (int left = 1 + among(8); left > 0; left--) {
            holds(at, 48 + among(25), ms(20, 900), 1);
            at += chance(30) ? ms(0, 8) : ms(40, 400);
        }
        return at;
    }
    int64_t within(int64_t at, int held, int64_t lasts) {
        const int64_t ends = holds(at, held, lasts);
        if (ends == at) return at + 1000;
        int64_t inside = at + (chance(30) ? ms(0, 8) : ms(20, 300));
        while (inside < ends) {
            const int kind = among(10);
            inside = kind < 5 ? turns(inside) : kind < 8 ? taps(inside, loopPad()) : kind < 9 ? taps(inside, aloop::kApcBeatPadNotes[among(4)]) : taps(inside, aloop::kApcBtnPlay);
            inside += ms(5, 400);
        }
        return std::max(ends, chance(50) ? inside : ends);
    }
};

#endif
