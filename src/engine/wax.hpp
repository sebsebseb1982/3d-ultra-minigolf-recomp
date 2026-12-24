#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace minigolf::engine {

// A decoded WAX sound (FUN_004179f0).
struct Sound {
    int channels = 1;
    int sampleRate = 0;
    std::vector<std::int16_t> samples;  // Interleaved.
    // Length that the game computes, in ticks of 1/60 s.
    std::uint32_t ticks = 0;
};

// Reads PCM and Sierra ADPCM sounds of 8 or 16 bits.
Sound decodeWax(std::span<const std::uint8_t> data);

}  // namespace minigolf::engine
