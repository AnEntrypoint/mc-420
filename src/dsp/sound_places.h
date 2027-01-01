#pragma once

#include <array>
#include <cstdint>

namespace aloop {

inline constexpr int kSoundShelves = 4;
inline constexpr int kFamiliesOnAShelf = 4;
inline constexpr int kSoundFamilies = kSoundShelves * kFamiliesOnAShelf;
inline constexpr int kSoundPlaces = 256;
inline constexpr int kSoundPlacesInAFamily = kSoundPlaces / kSoundFamilies;
inline constexpr const char* kSoundShelfNames[kSoundShelves] = { "STYLES", "CLUB", "SLOW", "TOOLS" };
inline constexpr const char* kSoundFamilyNames[kSoundFamilies] = { "PSY", "PSYDUB", "ROOTS", "DEEP", "GOA", "FOREST", "TECHNO", "RAVE", "HEAVY", "WAVE", "LOFI", "AMBIENT", "HITS", "FX", "VOICES", "WORLD" };
inline constexpr uint8_t kSoundAtPlace[kSoundPlaces] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
    16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31,
    32, 33, 34, 35, 36, 37, 38, 39, 40, 41, 42, 43, 44, 45, 46, 47,
    48, 49, 50, 51, 52, 53, 54, 55, 56, 57, 58, 59, 60, 61, 62, 63,
    156, 89, 157, 195, 168, 93, 171, 85, 170, 169, 196, 86, 67, 179, 197, 198,
    158, 130, 199, 200, 97, 109, 108, 118, 105, 107, 106, 132, 183, 185, 66, 151,
    166, 159, 201, 202, 94, 125, 126, 128, 172, 81, 68, 203, 182, 181, 127, 204,
    90, 161, 75, 205, 91, 92, 206, 84, 207, 173, 78, 129, 95, 178, 96, 208,
    160, 163, 165, 162, 76, 77, 88, 131, 101, 102, 98, 69, 176, 175, 164, 73,
    209, 210, 211, 212, 213, 82, 83, 174, 215, 214, 138, 177, 217, 216, 218, 87,
    219, 167, 220, 221, 225, 222, 223, 224, 226, 227, 228, 142, 229, 231, 232, 230,
    233, 234, 235, 149, 236, 237, 143, 180, 134, 139, 64, 65, 238, 184, 71, 70,
    186, 188, 187, 80, 189, 239, 240, 103, 190, 191, 192, 79, 193, 241, 242, 194,
    119, 122, 117, 110, 111, 243, 112, 244, 104, 116, 113, 114, 120, 124, 121, 123,
    152, 246, 245, 150, 153, 100, 115, 99, 72, 74, 154, 155, 247, 248, 250, 249,
    144, 135, 251, 252, 145, 146, 148, 147, 137, 141, 136, 133, 140, 253, 254, 255
};

inline constexpr std::array<uint8_t, kSoundPlaces> kPlaceOfSound = [] {
    std::array<uint8_t, kSoundPlaces> places{};
    for (int p = 0; p < kSoundPlaces; p++) places[kSoundAtPlace[p]] = (uint8_t)p;
    return places;
}();

constexpr bool everySoundHasItsPlace() {
    for (int p = 0; p < kSoundPlaces; p++) if (kPlaceOfSound[kSoundAtPlace[p]] != p) return false;
    return true;
}
static_assert(everySoundHasItsPlace(), "two places hold one sound: run tools/sweet-spots/places.py --write");

}
