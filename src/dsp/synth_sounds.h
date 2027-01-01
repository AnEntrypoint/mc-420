#pragma once

#include "synth_patch.h"

#include "shelf_sounds.h"
#include "catalog_sounds.h"
#include "lesson_sounds.h"

namespace aloop {

namespace synthpatch {


template <size_t... N>
constexpr std::array<Sound, (N + ...)> joinedSounds(const Sound (&... shelves)[N]) {
    std::array<Sound, (N + ...)> all{};
    size_t at = 0;
    const auto append = [&all, &at](const Sound& sound) { all[at++] = sound; };
    const auto appendEach = [&append](const auto& shelf) { for (const Sound& sound : shelf) append(sound); };
    (appendEach(shelves), ...);
    return all;
}

inline constexpr int kCanonicalSoundCount = (int)(sizeof kShelfSounds / sizeof *kShelfSounds);
inline constexpr int kCatalogSoundCount = (int)(sizeof kCatalogSounds / sizeof *kCatalogSounds);
inline constexpr int kLessonSoundCount = (int)(sizeof kLessonSounds / sizeof *kLessonSounds);
inline constexpr auto kAllSounds = joinedSounds(kShelfSounds, kCatalogSounds, kLessonSounds);

static_assert(kAllSounds.size() == (size_t)kSoundPlaces, "every sound has a place: run tools/sweet-spots/places.py --write");

inline const Sound* sounds(int& count) {
    count = (int)kAllSounds.size();
    return kAllSounds.data();
}

}

}
