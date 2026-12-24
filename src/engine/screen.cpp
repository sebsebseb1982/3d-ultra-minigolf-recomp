#include "engine/screen.hpp"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace minigolf::engine {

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
    const std::vector<std::uint8_t> sprite = images.decodeImage(index);
    std::vector<std::uint16_t> spriteDepth;
    if (depths != nullptr) {
        const auto opaque = sprite.size() -
                            static_cast<std::size_t>(std::count(sprite.begin(), sprite.end(), 0));
        spriteDepth = depths->decodeDepth(index, opaque);
    }
    auto source = sprite.begin();
    auto nextDepth = spriteDepth.begin();
    for (std::size_t row = 0; row < entry.height; ++row) {
        std::size_t target = (entry.y + row) * kWidth + entry.x;
        for (std::size_t column = 0; column < entry.width; ++column, ++source, ++target) {
            if (*source == 0) {
                continue;
            }
            if (depths != nullptr) {
                const std::uint16_t value = *nextDepth++;
                if (value > depth_[target]) {
                    continue;
                }
                depth_[target] = value;
            }
            pixels_[target] = *source;
        }
    }
}

}  // namespace minigolf::engine
