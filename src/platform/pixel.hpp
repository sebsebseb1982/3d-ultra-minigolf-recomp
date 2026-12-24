#pragma once

#include <SDL.h>

#include <cstdint>

namespace minigolf {

// The packed integer is 0xAABBGGRR: A, B, G, R from most to least significant.
inline constexpr std::uint32_t kSdlPixelFormat =
    static_cast<std::uint32_t>(SDL_PIXELFORMAT_ABGR8888);

constexpr std::uint32_t packPixel(std::uint8_t red, std::uint8_t green, std::uint8_t blue,
                                  std::uint8_t alpha) noexcept {
    return (static_cast<std::uint32_t>(alpha) << 24) |
           (static_cast<std::uint32_t>(blue) << 16) |
           (static_cast<std::uint32_t>(green) << 8) |
           static_cast<std::uint32_t>(red);
}

}  // namespace minigolf
