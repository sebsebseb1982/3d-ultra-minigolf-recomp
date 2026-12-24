#pragma once

#include "core/bmx.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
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
    // The same with the top left corner at a given place, clipped by the frame.
    void drawAt(const BmxFile& images, std::size_t index, const BmxFile* depths, int x, int y);
    // Resizes a sprite, ignoring depths (FUN_00409b30). As in the original,
    // nothing appears unless the result lies inside the frame.
    void drawScaled(const BmxFile& images, std::size_t index, int x, int y, int width,
                    int height);

    // What becomes of the pixels of a shape on a checkerboard.
    enum class Pattern {
        solid,        // Hidden where the frame is nearer.
        showThrough,  // One pixel out of two is drawn even when hidden.
        halved,       // One pixel out of two is never drawn.
    };
    // Resizes a square image of the given side to a square at a single depth
    // (FUN_00409e50), translating its colors.
    void drawSquare(std::span<const std::uint8_t> image, int side,
                    std::span<const std::uint8_t> colors, int x, int y, int size,
                    std::uint16_t depth, Pattern pattern);

    struct Point {
        int x = 0;
        int y = 0;
        std::uint16_t depth = 0;
    };
    // FUN_004128f0, which excludes the lowest row.
    void fillTriangle(std::array<Point, 3> corners, std::uint8_t color, Pattern pattern);
    // FUN_00430e00: ignores depths. Dashes are four pixels long.
    void drawLine(Point from, Point to, std::uint8_t color, bool dashed);
    // Ignores depths; pixels outside the frame are dropped.
    void setPixel(int x, int y, std::uint8_t color) noexcept;

private:
    // Rows of a triangle between two of its edges, in 16.16 fixed point.
    struct Edge {
        int x = 0;
        int xStep = 0;
        int depth = 0;
        int depthStep = 0;
    };
    bool accepts(int x, int y, int depth, Pattern pattern) const noexcept;
    static Edge edgeBetween(const Point& top, const Point& bottom);
    void fillRows(int& row, int count, Edge& left, Edge& right, std::uint8_t color,
                  Pattern pattern);

    std::vector<std::uint8_t> pixels_;
    std::vector<std::uint16_t> depth_;
};

}  // namespace minigolf::engine
