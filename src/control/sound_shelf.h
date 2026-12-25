#ifndef ALOOP_SOUND_SHELF_H
#define ALOOP_SOUND_SHELF_H

#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>

namespace aloop {

inline constexpr int kShelfFamilies = 4;
inline constexpr int kShelfKinds = 4;
inline constexpr int kShelfPlacesInAKind = 4;
inline constexpr int kSoundsInAFamily = kShelfKinds * kShelfPlacesInAKind;
inline constexpr int kKitsInAFamily = 4;
inline constexpr int kFirstSoundNumber = 25;
inline constexpr int kFirstKitNumber = 7;
inline constexpr int kNothingChosen = -1;
inline constexpr const char* kShelfFamilyNames[kShelfFamilies] = { "PSY", "PSYDUB", "ROOTS", "DEEP" };

struct ShelfPlace {
    int family = kNothingChosen;
    int place = kNothingChosen;
    bool there() const { return family >= 0; }
};

constexpr int soundNumberOf(ShelfPlace p) { return p.family < 0 ? kNothingChosen : kFirstSoundNumber + p.family * kSoundsInAFamily + p.place; }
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
        for (int f = 0; synthSound >= 0 && f < kShelfFamilies; f++)
            for (int p = 0; p < kSoundsInAFamily; p++) if (this->synthSound({ f, p }) == synthSound) return { f, p };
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

    std::array<std::atomic<int>, (size_t)(kShelfFamilies * kSoundsInAFamily)> m_sounds;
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
    if (!p.there() || synthSound < 0 || synthSound >= kShelfFamilies * kSoundsInAFamily) return false;
    soundShelf().offerSound(p, synthSound);
    return true;
}

inline bool offerCanonicalSound(int number) { return offerShelfSound(number, number - kFirstSoundNumber); }

inline void offerShelfKit(int number) {
    const ShelfPlace p = kitOfNumber(number);
    if (p.there()) soundShelf().offerKit(p);
}

}

#endif
