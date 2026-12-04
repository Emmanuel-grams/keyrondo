// EG Tessel is built into Keyrondo scrambled, so that it can't simply be copied out of the program as font files.
// It only keeps out the curious: Keyrondo has to unscramble the fonts to use them. Scrambling twice gives them back.
// Used by the build (tools/fontpack.cpp) and at the start (Theme). No Qt here: the build's tool runs without it.
#pragma once
#include <cstddef>
#include <cstdint>

namespace FontPack {
inline void scramble(char *data, std::size_t size) {
    std::uint64_t s = 0x4b6579726f6e646full ^ size;  // "Keyrondo"; each file gets its own stream
    for (std::size_t i = 0; i < size; i += 8) {      // splitmix64
        std::uint64_t z = (s += 0x9e3779b97f4a7c15ull);
        z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
        z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
        z ^= z >> 31;
        for (std::size_t j = 0; j < 8 && i + j < size; ++j) data[i + j] = char(static_cast<unsigned char>(data[i + j]) ^ static_cast<unsigned char>(z >> (8 * j)));
    }
}
}  // namespace FontPack
