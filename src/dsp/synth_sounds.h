#pragma once

#include "synth_patch.h"

#include "shelf_sounds.h"
#include "catalog_sounds.h"

namespace aloop {

namespace synthpatch {


template <size_t A, size_t B>
constexpr std::array<Sound, A + B> joinedSounds(const Sound (&a)[A], const Sound (&b)[B]) {
    std::array<Sound, A + B> all{};
    for (size_t i = 0; i < A; i++) all[i] = a[i];
    for (size_t i = 0; i < B; i++) all[A + i] = b[i];
    return all;
}

inline constexpr int kCanonicalSoundCount = (int)(sizeof kShelfSounds / sizeof *kShelfSounds);
inline constexpr int kCatalogSoundCount = (int)(sizeof kCatalogSounds / sizeof *kCatalogSounds);
inline constexpr auto kAllSounds = joinedSounds(kShelfSounds, kCatalogSounds);

inline const Sound* sounds(int& count) {
    count = (int)kAllSounds.size();
    return kAllSounds.data();
}

}

}
