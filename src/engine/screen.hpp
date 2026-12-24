#pragma once

#include "core/bmx.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace minigolf::engine {

// The game's 640x480 palettized frame and its 16-bit depth buffer, where
// smaller values are nearer.
class Screen {
public:
    static constexpr std::size_t kWidth = 640;
    static constexpr std::size_t kHeight = 480;
    static constexpr std::uint16_t kFarthest = 0xffff;

    Screen();

    const std::vector<std::uint8_t>& pixels() const noexcept { return pixels_; }
    const std::vector<std::uint16_t>& depth() const noexcept { return depth_; }

    // Replaces the whole frame, like FUN_00421dc0. A null image gives index 0,
    // a null depth map the farthest depth.
    void setBackground(const BmxFile* image, const BmxFile* depth);

    // Draws an opaque-where-nonzero sprite at the position stored with it.
    // Without depth maps (FUN_00431278) it ignores the depth buffer; with them
    // (FUN_0040a5b0) it is tested against it and updates it.
    // Sprites must lie inside the frame.
    void draw(const BmxFile& images, std::size_t index, const BmxFile* depths);

private:
    std::vector<std::uint8_t> pixels_;
    std::vector<std::uint16_t> depth_;
};

}  // namespace minigolf::engine
