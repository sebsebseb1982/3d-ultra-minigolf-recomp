#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace minigolf {

struct Color {
    std::uint8_t red = 0;
    std::uint8_t green = 0;
    std::uint8_t blue = 0;

    bool operator==(const Color&) const = default;
};

using Palette = std::array<Color, 256>;

// Entries 0-9 and 246-255 belong to Windows; the game never installs them.
inline constexpr std::size_t kFirstGameColor = 10;
inline constexpr std::size_t kLastGameColor = 245;
inline constexpr std::size_t kFirstCourseColor = 45;

// Reads a RIFF PAL file such as the PALETTE resources of MINIGOLF.EXE.
Palette parseRiffPalette(std::span<const std::uint8_t> data);

// Replaces entries 45-245 with those of a course RMP resource, like
// FUN_004274c0: five 256-byte remapping tables precede the palette.
void installCourseColors(Palette& palette, std::span<const std::uint8_t> rmp);

// The five tables of an RMP resource. A table replaces the colors of a ball
// or of the putter: table[index] is the color drawn for a pixel of index.
inline constexpr std::size_t kRemapTables = 5;
std::span<const std::uint8_t> remapTable(std::span<const std::uint8_t> rmp, std::size_t table);

// Brightness setting of the game: 1 changes nothing (FUN_00401d20).
void applyGamma(Palette& palette, double gamma);

// Closest entry among those that the game may use (FUN_00431b50).
std::uint8_t nearestColor(const Palette& palette, const Color& color);

}  // namespace minigolf
