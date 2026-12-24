#include "engine/font.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace minigolf::engine {
namespace {

constexpr std::size_t kCharacters = 256;
constexpr std::uint32_t kLargestHeight = 256;

std::uint32_t readU32(const std::vector<std::uint8_t>& data, std::size_t offset) {
    if (offset > data.size() || data.size() - offset < 4) {
        throw std::runtime_error("Truncated font");
    }
    return data[offset] | std::uint32_t{data[offset + 1]} << 8 |
           std::uint32_t{data[offset + 2]} << 16 | std::uint32_t{data[offset + 3]} << 24;
}

}  // namespace

Font::Font(std::vector<std::uint8_t> data) : data_(std::move(data)) {
    constexpr std::string_view kMagic = "FNX:";
    if (data_.size() < 0x28 || !std::equal(kMagic.begin(), kMagic.end(), data_.begin())) {
        throw std::runtime_error("Not an FNX font");
    }
    monochrome_ = data_[6] == 1;
    const std::uint32_t height = readU32(data_, 0x0c);
    first_ = readU32(data_, 0x14);
    count_ = readU32(data_, 0x18);
    offsets_ = readU32(data_, 0x1c);
    widths_ = readU32(data_, 0x20);
    bits_ = readU32(data_, 0x24);
    if (height == 0 || height > kLargestHeight || first_ + std::uint64_t{count_} > kCharacters ||
        widths_ > data_.size() || data_.size() - widths_ < kCharacters) {
        throw std::runtime_error("Invalid FNX header");
    }
    height_ = static_cast<int>(height);
    for (std::uint32_t index = 0; index < count_; ++index) {
        const std::size_t width = data_[widths_ + first_ + index];
        const std::size_t stride = monochrome_ ? (width + 7) / 8 : width;
        const std::uint64_t start =
            std::uint64_t{bits_} + readU32(data_, offsets_ + index * std::size_t{4});
        if (start + stride * height > data_.size()) {
            throw std::runtime_error("Truncated font");
        }
    }
}

std::size_t Font::glyphWidth(char character) const {
    return data_[widths_ + static_cast<std::uint8_t>(character)];
}

int Font::width(std::string_view text, unsigned style) const {
    std::size_t total = (style & kBold) != 0 ? text.size() : 0;
    for (const char character : text) {
        total += glyphWidth(character);
    }
    return static_cast<int>(total);
}

int Font::draw(Screen& screen, int x, int y, std::string_view text, unsigned style,
               std::uint8_t color, std::uint8_t shadow) const {
    const bool bold = (style & kBold) != 0;
    for (const char character : text) {
        const std::uint32_t code = static_cast<std::uint8_t>(character);
        const std::size_t width = glyphWidth(character);
        if (code < first_ || code - first_ >= count_ || width == 0) {
            continue;
        }
        if (character == ' ') {  // The bold style does not widen it.
            x += static_cast<int>(width);
            continue;
        }
        const std::size_t stride = monochrome_ ? (width + 7) / 8 : width;
        const std::size_t start =
            bits_ + readU32(data_, offsets_ + (code - first_) * std::size_t{4});
        for (int row = 0; row < height_; ++row) {
            const std::size_t line = start + static_cast<std::size_t>(row) * stride;
            bool previous = false;
            for (std::size_t column = 0; column < width; ++column) {
                const int value = monochrome_
                                      ? (data_[line + column / 8] >> (7 - column % 8)) & 1
                                      : data_[line + column];
                const int target = x + static_cast<int>(column);
                if (value != 0) {
                    const auto stroke = monochrome_ ? color : static_cast<std::uint8_t>(value);
                    screen.setPixel(target, y + row, stroke);
                    if (bold) {
                        screen.setPixel(target + 1, y + row, stroke);
                    }
                } else if (previous && (style & kShadow) != 0) {
                    screen.setPixel(target, y + row, shadow);
                }
                previous = value != 0;
            }
        }
        x += static_cast<int>(width) + (bold ? 1 : 0);
    }
    return x;
}

}  // namespace minigolf::engine
