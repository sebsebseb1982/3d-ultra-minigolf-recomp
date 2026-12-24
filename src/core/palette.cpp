#include "core/palette.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace minigolf {
namespace {

constexpr std::size_t kEntrySize = 4;
constexpr std::size_t kRiffHeaderSize = 24;
constexpr std::size_t kRiffSize = kRiffHeaderSize + 256 * kEntrySize;
constexpr std::size_t kRmpPaletteOffset = 5 * 256;
constexpr std::size_t kRmpSize = kRmpPaletteOffset + 256 * kEntrySize;

Color readColor(std::span<const std::uint8_t> entries, std::size_t index) {
    const auto entry = entries.subspan(index * kEntrySize, kEntrySize);
    return Color{entry[0], entry[1], entry[2]};
}

}  // namespace

Palette parseRiffPalette(std::span<const std::uint8_t> data) {
    // RIFF, size, "PAL data", size, version 0x300, 256 colors.
    constexpr std::array<std::uint8_t, kRiffHeaderSize> header{
        'R', 'I', 'F', 'F', 0x10, 0x04, 0, 0, 'P',  'A',  'L',  ' ',
        'd', 'a', 't', 'a', 0x04, 0x04, 0, 0, 0x00, 0x03, 0x00, 0x01};
    if (data.size() < kRiffSize || !std::equal(header.begin(), header.end(), data.begin())) {
        throw std::runtime_error("Not a 256-color RIFF palette");
    }
    Palette palette;
    for (std::size_t index = 0; index < palette.size(); ++index) {
        palette[index] = readColor(data.subspan(kRiffHeaderSize), index);
    }
    return palette;
}

void installCourseColors(Palette& palette, std::span<const std::uint8_t> rmp) {
    if (rmp.size() != kRmpSize) {
        throw std::runtime_error("Unexpected RMP size");
    }
    for (std::size_t index = kFirstCourseColor; index <= kLastGameColor; ++index) {
        palette[index] = readColor(rmp.subspan(kRmpPaletteOffset), index);
    }
}

std::span<const std::uint8_t> remapTable(std::span<const std::uint8_t> rmp, std::size_t table) {
    if (rmp.size() != kRmpSize || table >= kRemapTables) {
        throw std::runtime_error("Unexpected RMP table");
    }
    return rmp.subspan(table * 256, 256);
}

void applyGamma(Palette& palette, double gamma) {
    if (!(gamma > 0) || gamma == 1) {
        return;
    }
    const auto correct = [exponent = 1 / gamma](std::uint8_t value) {
        const double corrected = std::pow(value / 255.0, exponent) * 255.0 + 0.5;
        return static_cast<std::uint8_t>(std::clamp(corrected, 0.0, 255.0));
    };
    for (std::size_t index = kFirstCourseColor; index <= kLastGameColor; ++index) {
        Color& color = palette[index];
        color = {correct(color.red), correct(color.green), correct(color.blue)};
    }
}

std::uint8_t nearestColor(const Palette& palette, const Color& color) {
    const auto square = [](int a, int b) { return (a - b) * (a - b); };
    std::size_t best = kFirstGameColor;
    int bestDistance = 0x30000;
    // The last color is left out, as in the original.
    for (std::size_t index = kFirstGameColor; index < kLastGameColor; ++index) {
        const Color& entry = palette[index];
        const int distance = square(color.red, entry.red) + square(color.green, entry.green) +
                             square(color.blue, entry.blue);
        if (distance < bestDistance) {
            bestDistance = distance;
            best = index;
        }
    }
    return static_cast<std::uint8_t>(best);
}

}  // namespace minigolf
