#pragma once

#include "core/win_resources.hpp"
#include "engine/screen.hpp"
#include "engine/truetype.hpp"

#include <cstdint>
#include <string_view>
#include <vector>

namespace minigolf::ui {

struct Rect {
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;

    bool contains(int px, int py) const noexcept {
        return px >= x && py >= y && px < x + width && py < y + height;
    }
};

enum class Align { left, center, right };

// A 640x480 picture of 0xffBBGGRR values. Everything is clipped by it.
class Canvas {
public:
    static constexpr int kWidth = 640;
    static constexpr int kHeight = 480;

    Canvas() : pixels_(static_cast<std::size_t>(kWidth) * kHeight, 0xff000000U) {}

    const std::vector<std::uint32_t>& pixels() const noexcept { return pixels_; }
    std::vector<std::uint32_t>& pixels() noexcept { return pixels_; }

    void fill(const Rect& area, const Color& color);
    void frame(const Rect& area, const Color& topLeft, const Color& bottomRight);
    // Repeats an image from the middle of the first row (FUN_0042a500).
    void tile(const IndexedImage& image);
    // Draws the part of the image that starts at the given column at the top
    // left corner of the area, and clips it by the area.
    void draw(const IndexedImage& image, const Rect& area, int column = 0);
    void draw(const PointerImage& image, int x, int y);
    void draw(const IconImage& icon, int x, int y);
    void draw(const engine::Screen& screen, const Palette& palette);
    // Pixels like those of the canvas, without the highest byte.
    void drawCentered(const std::vector<std::uint32_t>& pixels, int width, int height);
    // Centers a line of text vertically in an area, which clips it.
    void text(const engine::TrueTypeFont& font, int size, const Color& color, const Rect& area,
              Align align, std::string_view text) {
        this->text(font, size, color, area, align, text, area);
    }
    // The same, clipped by something else.
    void text(const engine::TrueTypeFont& font, int size, const Color& color, const Rect& area,
              Align align, std::string_view text, const Rect& clip);

private:
    void setPixel(int x, int y, std::uint32_t color) noexcept {
        if (x >= 0 && y >= 0 && x < kWidth && y < kHeight) {
            pixels_[static_cast<std::size_t>(y * kWidth + x)] = color;
        }
    }

    std::vector<std::uint32_t> pixels_;
};

}  // namespace minigolf::ui
