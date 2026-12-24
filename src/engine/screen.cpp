#include "engine/screen.hpp"

#include <algorithm>
#include <cstdlib>
#include <stdexcept>
#include <utility>

namespace minigolf::engine {
namespace {

bool inside(int x, int y) noexcept {
    return x >= 0 && y >= 0 && x < static_cast<int>(Screen::kWidth) &&
           y < static_cast<int>(Screen::kHeight);
}
std::size_t offset(int x, int y) noexcept {
    return static_cast<std::size_t>(y) * Screen::kWidth + static_cast<std::size_t>(x);
}
// 16.16 step from one pixel of a resized image to the next.
int fixedRatio(int source, int target) {
    return static_cast<int>(double(source) / target * 65536.0);
}

}  // namespace

Screen::Screen() : pixels_(kWidth * kHeight), depth_(kWidth * kHeight, kFarthest) {}

void Screen::setBackground(const BmxFile* image, const BmxFile* depth) {
    // Decode both before changing anything, so that an error leaves the frame.
    std::vector<std::uint8_t> pixels(pixels_.size());
    std::vector<std::uint16_t> depths(depth_.size(), kFarthest);
    if (image != nullptr) {
        pixels = image->decodeImage(0);
        if (pixels.size() != pixels_.size() || image->entries()[0].width != kWidth) {
            throw std::runtime_error("Background is not 640x480");
        }
    }
    if (depth != nullptr) {
        depths = depth->decodeDepth(0, depths.size());
    }
    pixels_ = std::move(pixels);
    depth_ = std::move(depths);
}

void Screen::draw(const BmxFile& images, std::size_t index, const BmxFile* depths) {
    const BmxEntry& entry = images.entries().at(index);
    if (entry.empty()) {
        return;
    }
    if (std::size_t{entry.x} + entry.width > kWidth || std::size_t{entry.y} + entry.height > kHeight) {
        throw std::runtime_error("Sprite outside the frame");
    }
    drawAt(images, index, depths, entry.x, entry.y);
}

void Screen::drawAt(const BmxFile& images, std::size_t index, const BmxFile* depths, int x,
                    int y) {
    const BmxEntry& entry = images.entries().at(index);
    if (entry.empty()) {
        return;
    }
    const std::vector<std::uint8_t> sprite = images.decodeImage(index);
    std::vector<std::uint16_t> spriteDepth;
    if (depths != nullptr) {
        const auto opaque = sprite.size() -
                            static_cast<std::size_t>(std::count(sprite.begin(), sprite.end(), 0));
        spriteDepth = depths->decodeDepth(index, opaque);
    }
    auto source = sprite.begin();
    auto nextDepth = spriteDepth.begin();
    for (int row = y; row < y + entry.height; ++row) {
        for (int column = x; column < x + entry.width; ++column, ++source) {
            if (*source == 0) {
                continue;
            }
            const std::uint16_t value = depths != nullptr ? *nextDepth++ : std::uint16_t{0};
            if (!inside(column, row)) {
                continue;
            }
            const std::size_t target = offset(column, row);
            if (depths != nullptr) {
                if (value > depth_[target]) {
                    continue;
                }
                depth_[target] = value;
            }
            pixels_[target] = *source;
        }
    }
}

void Screen::drawScaled(const BmxFile& images, std::size_t index, int x, int y, int width,
                        int height) {
    const BmxEntry& entry = images.entries().at(index);
    if (entry.empty() || width <= 0 || height <= 0 || x < 0 || y < 0 ||
        x + width > static_cast<int>(kWidth) || y + height > static_cast<int>(kHeight)) {
        return;
    }
    const std::vector<std::uint8_t> sprite = images.decodeImage(index);
    const int columnStep = fixedRatio(entry.width, width);
    const int rowStep = fixedRatio(entry.height, height);
    for (int row = 0; row < height; ++row) {
        const int sourceRow = (row * rowStep) >> 16;
        if (sourceRow >= entry.height) {
            return;
        }
        for (int column = 0; column < width; ++column) {
            const int sourceColumn = (column * columnStep) >> 16;
            if (sourceColumn >= entry.width) {
                break;
            }
            const std::uint8_t pixel =
                sprite[static_cast<std::size_t>(sourceRow * entry.width + sourceColumn)];
            if (pixel != 0) {
                pixels_[offset(x + column, y + row)] = pixel;
            }
        }
    }
}

void Screen::drawSquare(std::span<const std::uint8_t> image, int side,
                        std::span<const std::uint8_t> colors, int x, int y, int size,
                        std::uint16_t depth, Pattern pattern) {
    if (side <= 0 || size <= 0 || image.size() < static_cast<std::size_t>(side * side) ||
        colors.size() < 256) {
        throw std::invalid_argument("Invalid square image");
    }
    const int step = fixedRatio(side, size);
    const int lastRow = std::min(y + size, static_cast<int>(kHeight));
    const int lastColumn = std::min(x + size, static_cast<int>(kWidth));
    for (int row = std::max(y, 0); row < lastRow; ++row) {
        const int sourceRow = std::min(((row - y) * step) >> 16, side - 1) * side;
        for (int column = std::max(x, 0); column < lastColumn; ++column) {
            const int sourceColumn = std::min(((column - x) * step) >> 16, side - 1);
            const std::uint8_t pixel = image[static_cast<std::size_t>(sourceRow + sourceColumn)];
            if (pixel != 0 && accepts(column, row, depth, pattern)) {
                pixels_[offset(column, row)] = colors[pixel];
                depth_[offset(column, row)] = depth;
            }
        }
    }
}

void Screen::setPixel(int x, int y, std::uint8_t color) noexcept {
    if (inside(x, y)) {
        pixels_[offset(x, y)] = color;
    }
}

bool Screen::accepts(int x, int y, int depth, Pattern pattern) const noexcept {
    const bool odd = ((x + y) & 1) != 0;
    const bool visible = depth <= depth_[offset(x, y)];
    switch (pattern) {
        case Pattern::showThrough: return visible || odd;
        case Pattern::halved: return visible && odd;
        default: return visible;
    }
}

Screen::Edge Screen::edgeBetween(const Point& top, const Point& bottom) {
    const int inverse = 0x10000 / (bottom.y - top.y);
    Edge edge;
    edge.xStep = (bottom.x - top.x) * inverse;
    edge.x = top.x * 0x10000 - edge.xStep + 0xffff;
    edge.depthStep = (bottom.depth - top.depth) * inverse;
    // Unsigned: a far depth overflows, then comes back within range.
    edge.depth = static_cast<int>(static_cast<std::uint32_t>(top.depth) * 0x10000U -
                                  static_cast<std::uint32_t>(edge.depthStep) + 0xffffU);
    return edge;
}

// FUN_00412750 and FUN_004125c0. Edges do not advance above the frame, and
// their depths only where the row is visible, as in the original.
void Screen::fillRows(int& row, int count, Edge& left, Edge& right, std::uint8_t color,
                      Pattern pattern) {
    const auto advance = [](int value, int step) {
        return static_cast<int>(static_cast<std::uint32_t>(value) +
                                static_cast<std::uint32_t>(step));
    };
    for (; count > 0; --count, ++row) {
        if (row < 0 || row >= static_cast<int>(kHeight)) {
            continue;
        }
        left.x = advance(left.x, left.xStep);
        right.x = advance(right.x, right.xStep);
        const int first = left.x >> 16;
        const int last = right.x >> 16;
        if (first > last || first >= static_cast<int>(kWidth) || last < 0) {
            continue;
        }
        left.depth = advance(left.depth, left.depthStep);
        right.depth = advance(right.depth, right.depthStep);
        int depth = left.depth >> 16;
        const int step = last > first ? ((right.depth >> 16) - depth) / (last - first) : 0;
        for (int column = first; column <= last; ++column, depth += step) {
            if (inside(column, row) && accepts(column, row, depth, pattern)) {
                pixels_[offset(column, row)] = color;
                depth_[offset(column, row)] = static_cast<std::uint16_t>(depth);
            }
        }
    }
}

void Screen::fillTriangle(std::array<Point, 3> corners, std::uint8_t color, Pattern pattern) {
    std::sort(corners.begin(), corners.end(), [](const Point& a, const Point& b) {
        return a.y != b.y ? a.y < b.y : a.x < b.x;
    });
    const Point& top = corners[0];
    Point left = corners[2];
    Point right = corners[1];
    if (!((right.y - top.y) * (left.x - top.x) < (left.y - top.y) * (right.x - top.x))) {
        std::swap(left, right);
    }
    const auto [first, last] = std::minmax({top.x, left.x, right.x});
    if (first >= static_cast<int>(kWidth) || last < 0 || top.y >= static_cast<int>(kHeight) ||
        corners[2].y < 0 || left.y == top.y) {
        return;
    }
    int row = top.y;
    Edge leftEdge = edgeBetween(top, left);
    if (right.y == top.y) {
        Edge rightEdge = edgeBetween(right, left);
        fillRows(row, left.y - top.y, leftEdge, rightEdge, color, pattern);
        return;
    }
    Edge rightEdge = edgeBetween(top, right);
    fillRows(row, std::min(left.y, right.y) - top.y, leftEdge, rightEdge, color, pattern);
    if (right.y < left.y) {
        rightEdge = edgeBetween(right, left);
        fillRows(row, left.y - right.y, leftEdge, rightEdge, color, pattern);
    } else if (left.y < right.y) {
        leftEdge = edgeBetween(left, right);
        fillRows(row, right.y - left.y, leftEdge, rightEdge, color, pattern);
    }
}

// FUN_00430ed0.
void Screen::drawLine(Point from, Point to, std::uint8_t color, bool dashed) {
    const int width = to.x - from.x;
    const int height = to.y - from.y;
    const bool horizontal = std::abs(height) < std::abs(width);
    if (width == 0 && height == 0) {
        return;
    }
    if (horizontal ? to.x < from.x : to.y < from.y) {
        std::swap(from, to);
    }
    const int step = horizontal ? height * 0x10000 / width : width * 0x10000 / height;
    const int first = horizontal ? from.x : from.y;
    const int last = horizontal ? to.x : to.y;
    std::int64_t across = std::int64_t{horizontal ? from.y : from.x} * 0x10000;
    for (int along = first; along <= last; ++along, across += step) {
        if (dashed && (along & 4) == 0) {
            continue;
        }
        const auto other = static_cast<int>(across >> 16);
        setPixel(horizontal ? along : other, horizontal ? other : along, color);
    }
}

}  // namespace minigolf::engine
