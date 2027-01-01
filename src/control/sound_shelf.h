#ifndef ALOOP_SOUND_SHELF_H
#define ALOOP_SOUND_SHELF_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

#include "../dsp/sound_places.h"

namespace aloop {

inline constexpr int kShelfFamilies = 4;
inline constexpr int kShelfKinds = 4;
inline constexpr int kShelfPlacesInAKind = 4;
inline constexpr int kSoundsInAFamily = kShelfKinds * kShelfPlacesInAKind;
inline constexpr int kNumberedSounds = kShelfFamilies * kSoundsInAFamily;
static_assert(kFamiliesOnAShelf == kShelfFamilies && kSoundPlacesInAFamily == kSoundsInAFamily);
inline constexpr int kKitsInAFamily = 4;
inline constexpr int kFirstSoundNumber = 25;
inline constexpr int kFirstKitNumber = 7;
inline constexpr int kNothingChosen = -1;

struct ShelfPlace {
    int family = kNothingChosen;
    int place = kNothingChosen;
    bool there() const { return family >= 0; }
};

constexpr int soundPlaceOf(ShelfPlace p) { return p.family < 0 ? kNothingChosen : p.family * kSoundsInAFamily + p.place; }
constexpr int soundNumberOf(ShelfPlace p) { return p.family < 0 || p.family >= kShelfFamilies ? kNothingChosen : kFirstSoundNumber + soundPlaceOf(p); }
constexpr int kitNumberOf(ShelfPlace p) { return p.family < 0 ? kNothingChosen : kFirstKitNumber + p.family * kKitsInAFamily + p.place; }

constexpr ShelfPlace placeOfNumber(int number, int first, int inAFamily) {
    const int at = number - first;
    return at < 0 || at >= kShelfFamilies * inAFamily ? ShelfPlace{} : ShelfPlace{ at / inAFamily, at % inAFamily };
}
constexpr ShelfPlace soundOfNumber(int number) { return placeOfNumber(number, kFirstSoundNumber, kSoundsInAFamily); }
constexpr ShelfPlace kitOfNumber(int number) { return placeOfNumber(number, kFirstKitNumber, kKitsInAFamily); }

class SoundShelf {
public:
    SoundShelf() { clear(); }

    void clear() {
        for (auto& each : m_sounds) each.store(kNothingChosen, std::memory_order_relaxed);
        m_kits.store(0, std::memory_order_relaxed);
        m_kitThatPlays.store(kNothingChosen, std::memory_order_relaxed);
    }

    void offerSound(ShelfPlace p, int synthSound) { m_sounds[soundAt(p)].store(synthSound, std::memory_order_release); }
    int synthSound(ShelfPlace p) const { return p.there() ? m_sounds[soundAt(p)].load(std::memory_order_acquire) : kNothingChosen; }
    bool hasSounds() const {
        for (const auto& each : m_sounds) if (each.load(std::memory_order_acquire) >= 0) return true;
        return false;
    }
    ShelfPlace placeOfSynthSound(int synthSound) const {
        for (int at = 0; synthSound >= 0 && at < kSoundPlaces; at++)
            if (m_sounds[(size_t)at].load(std::memory_order_acquire) == synthSound) return { at / kSoundsInAFamily, at % kSoundsInAFamily };
        return {};
    }

    void offerKit(ShelfPlace p) { m_kits.fetch_or(1u << kitAt(p), std::memory_order_release); }
    bool hasKit(ShelfPlace p) const { return p.there() && (m_kits.load(std::memory_order_acquire) >> kitAt(p) & 1u); }
    bool hasKits() const { return m_kits.load(std::memory_order_acquire) != 0; }

    void askForKit(ShelfPlace p) {
        const uint32_t asked = m_asked.load(std::memory_order_relaxed);
        m_asked.store(((asked >> 8) + 1u) << 8 | (uint32_t)kitNumberOf(p), std::memory_order_release);
    }
    bool takeAskedKit(uint32_t& seen, ShelfPlace& kit) const {
        const uint32_t asked = m_asked.load(std::memory_order_acquire);
        if (asked == seen) return false;
        seen = asked;
        kit = kitOfNumber((int)(asked & 0xFFu));
        return kit.there();
    }
    void kitPlays(ShelfPlace p) { m_kitThatPlays.store(kitNumberOf(p), std::memory_order_release); }
    ShelfPlace kitThatPlays() const { return kitOfNumber(m_kitThatPlays.load(std::memory_order_acquire)); }

private:
    static size_t soundAt(ShelfPlace p) { return (size_t)(p.family * kSoundsInAFamily + p.place); }
    static int kitAt(ShelfPlace p) { return p.family * kKitsInAFamily + p.place; }

    std::array<std::atomic<int>, (size_t)kSoundPlaces> m_sounds;
    std::atomic<uint32_t> m_kits{ 0 };
    std::atomic<uint32_t> m_asked{ 0 };
    std::atomic<int> m_kitThatPlays{ kNothingChosen };
};

inline SoundShelf& soundShelf() {
    static SoundShelf shelf;
    return shelf;
}

inline bool offerShelfSound(int number, int synthSound) {
    const ShelfPlace p = soundOfNumber(number);
    if (!p.there() || synthSound < 0 || synthSound >= kSoundPlaces) return false;
    soundShelf().offerSound(p, synthSound);
    return true;
}

inline bool offerCanonicalSound(int number) { return offerShelfSound(number, number - kFirstSoundNumber); }

inline void offerTheOtherShelves() {
    for (int at = kNumberedSounds; at < kSoundPlaces; at++) soundShelf().offerSound({ at / kSoundsInAFamily, at % kSoundsInAFamily }, kSoundAtPlace[at]);
}

inline void offerShelfKit(int number) {
    const ShelfPlace p = kitOfNumber(number);
    if (p.there()) soundShelf().offerKit(p);
}

}

#endif
