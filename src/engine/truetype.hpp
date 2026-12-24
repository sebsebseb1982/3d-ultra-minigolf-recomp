#pragma once

#include <cstdint>
#include <map>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

namespace minigolf::engine {

// Draws the characters of a TrueType font, without its hinting programs.
class TrueTypeFont {
public:
    struct Glyph {
        int left = 0;  // From the pen to the first column.
        int top = 0;   // From the base line up to the first row.
        int width = 0;
        int height = 0;
        float advance = 0;
        std::vector<std::uint8_t> coverage;  // 0 to 255.
    };

    explicit TrueTypeFont(std::vector<std::uint8_t> file);

    // Characters are in Windows-1252; size is the height of an em in pixels.
    const Glyph& glyph(char character, int size) const;
    int width(std::string_view text, int size) const;
    // Distances from the base line to the top and to the bottom of a line.
    int ascent(int size) const;
    int descent(int size) const;

private:
    struct Point {
        float x = 0;
        float y = 0;
    };
    using Contour = std::vector<Point>;  // Closed polygon.

    std::span<const std::uint8_t> table(const char* tag) const;
    std::uint32_t glyphIndex(std::uint32_t character) const;
    void addOutline(std::uint32_t index, std::vector<Contour>& contours, int depth) const;
    Glyph rasterize(std::uint32_t index, int size) const;

    std::vector<std::uint8_t> file_;
    std::span<const std::uint8_t> characters_;  // Format 4 subtable of cmap.
    bool symbols_ = false;
    std::span<const std::uint8_t> locations_;
    std::span<const std::uint8_t> glyphs_;
    std::span<const std::uint8_t> metrics_;
    std::uint32_t metricCount_ = 0;
    bool longLocations_ = false;
    float unitsPerEm_ = 1;
    int ascender_ = 0;
    int descender_ = 0;
    mutable std::map<std::pair<char, int>, Glyph> cache_;
};

}  // namespace minigolf::engine
