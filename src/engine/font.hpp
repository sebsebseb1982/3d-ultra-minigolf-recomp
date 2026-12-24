#pragma once

#include "engine/screen.hpp"

#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace minigolf::engine {

// A bitmap font of the game (FNX file, FUN_004286b0 and following).
class Font {
public:
    enum Style : unsigned {
        kPlain = 0,
        kShadow = 1,  // Black pixels on the right of the strokes.
        kBold = 2,
    };

    explicit Font(std::vector<std::uint8_t> data);

    int height() const noexcept { return height_; }
    // Text is in the Windows-1252 encoding of the game's files.
    int width(std::string_view text, unsigned style) const;
    // Returns the position that follows the text. Strokes of fonts with their
    // own colors ignore the given one.
    int draw(Screen& screen, int x, int y, std::string_view text, unsigned style,
             std::uint8_t color, std::uint8_t shadow) const;

private:
    std::size_t glyphWidth(char character) const;

    std::vector<std::uint8_t> data_;
    bool monochrome_ = true;
    int height_ = 0;
    std::uint32_t first_ = 0;
    std::uint32_t count_ = 0;
    std::size_t offsets_ = 0;
    std::size_t widths_ = 0;
    std::size_t bits_ = 0;
};

}  // namespace minigolf::engine
