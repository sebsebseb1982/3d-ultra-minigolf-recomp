#pragma once

#include <cstdint>

namespace minigolf::game {

// The game's 32-bit linear-feedback shift register (FUN_0042a460). The
// original seeds it with GetTickCount(); zero would only yield zeros.
class Random {
public:
    explicit Random(std::uint32_t seed) : state_(seed != 0 ? seed : 1) {}

    std::uint32_t next() noexcept {
        const std::uint32_t x = state_;
        state_ = (((x << 25) ^ (x << 27) ^ (x << 29) ^ (x << 30) ^ (x << 31) ^ x) & 0x80000000U) |
                 (x >> 1);
        return state_;
    }
    // A value from first to last, both included (FUN_0042a4a0).
    int range(int first, int last) noexcept {
        if (first >= last) {
            return first;
        }
        return first + static_cast<int>(next() % static_cast<std::uint32_t>(last - first + 1));
    }

private:
    std::uint32_t state_;
};

}  // namespace minigolf::game
