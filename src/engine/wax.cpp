#include "engine/wax.hpp"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace minigolf::engine {
namespace {

constexpr std::size_t kHeaderSize = 0x1e;
constexpr std::uint32_t kPcm = 1;
constexpr std::uint32_t kAdpcm = 4;
constexpr std::uint32_t kLargestSound = 64 * 1024 * 1024;
constexpr int kHighestRate = 96'000;

constexpr std::array<int, 8> kIndexChanges = {-1, -1, -1, -1, 2, 4, 6, 8};
constexpr std::array<int, 89> kSteps = {
    7,     8,     9,     10,    11,    12,    13,    14,    16,    17,    19,    21,    23,
    25,    28,    31,    34,    37,    41,    45,    50,    55,    60,    66,    73,    80,
    88,    97,    107,   118,   130,   143,   157,   173,   190,   209,   230,   253,   279,
    307,   337,   371,   408,   449,   494,   544,   598,   658,   724,   796,   876,   963,
    1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,  2272,  2499,  2749,  3024,  3327,
    3660,  4026,  4428,  4871,  5358,  5894,  6484,  7132,  7845,  8630,  9493,  10442, 11487,
    12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767};

std::uint32_t readU32(std::span<const std::uint8_t> data, std::size_t offset) {
    return data[offset] | std::uint32_t{data[offset + 1]} << 8 |
           std::uint32_t{data[offset + 2]} << 16 | std::uint32_t{data[offset + 3]} << 24;
}

struct AdpcmState {
    int predictor = 0;
    int index = 0;

    std::int16_t decode(int code) {
        const int delta = (kSteps[static_cast<std::size_t>(index)] * (2 * (code & 7) + 1)) >> 3;
        predictor = std::clamp((code & 8) != 0 ? predictor - delta : predictor + delta, -32768,
                               32767);
        index = std::clamp(index + kIndexChanges[static_cast<std::size_t>(code & 7)], 0,
                           static_cast<int>(kSteps.size()) - 1);
        return static_cast<std::int16_t>(predictor);
    }
};

}  // namespace

Sound decodeWax(std::span<const std::uint8_t> data) {
    if (data.size() < kHeaderSize || !(data[0] == 'W' && data[1] == 'A' && data[2] == 'X')) {
        throw std::runtime_error("Not a WAX sound");
    }
    const std::uint32_t type = readU32(data, 4);
    const std::uint32_t size = readU32(data, 8);  // Once decoded.
    const int channels = data[0x0e] | data[0x0f] << 8;
    const std::uint32_t rate = readU32(data, 0x10);
    const int bits = data[0x1a] | data[0x1b] << 8;
    if ((type != kPcm && type != kAdpcm) || (channels != 1 && channels != 2) || rate == 0 ||
        rate > kHighestRate || (bits != 8 && bits != 16) || size > kLargestSound) {
        throw std::runtime_error("Unsupported WAX sound");
    }
    Sound sound;
    sound.channels = channels;
    sound.sampleRate = static_cast<int>(rate);
    // As in the original, which forgets the number of channels.
    const std::uint32_t speed = static_cast<std::uint32_t>(bits / 8) * rate;
    sound.ticks = static_cast<std::uint32_t>((std::uint64_t{size} * 60 + speed - 1) / speed);

    const auto payload = data.subspan(kHeaderSize);
    if (type == kAdpcm) {
        // FUN_004313d0 decodes a single stream, even for a sound of two channels
        // (WINDMILL.014): the samples it gives are then left and right in turn.
        AdpcmState state;
        sound.samples.reserve(payload.size() * 2);
        for (const std::uint8_t byte : payload) {
            for (const int code : {byte & 0xf, byte >> 4}) {
                sound.samples.push_back(state.decode(code));
            }
        }
    } else if (bits == 8) {
        for (const std::uint8_t byte : payload) {
            sound.samples.push_back(static_cast<std::int16_t>((byte - 128) * 256));
        }
    } else {
        for (std::size_t index = 0; index + 1 < payload.size(); index += 2) {
            sound.samples.push_back(
                static_cast<std::int16_t>(payload[index] | payload[index + 1] << 8));
        }
    }
    sound.samples.resize(sound.samples.size() - sound.samples.size() %
                                                    static_cast<std::size_t>(channels));
    return sound;
}

}  // namespace minigolf::engine
