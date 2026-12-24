#pragma once

#include "core/palette.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace minigolf {

// An uncompressed image, stored from top to bottom.
struct IndexedImage {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> pixels;
    Palette palette{};
    // Of a 24-bit image, which has no indexes: only OPPICK in the French game.
    std::vector<Color> colors{};

    Color color(std::size_t pixel) const {
        return colors.empty() ? palette[pixels[pixel]] : colors[pixel];
    }
};

// Reads the contents of a BITMAP resource, which is a BMP file without its
// 14-byte file header.
IndexedImage parseDib(std::span<const std::uint8_t> data);
IndexedImage parseBmp(std::span<const std::uint8_t> file);

struct IconImage {
    IndexedImage image;
    std::vector<bool> opaque;  // For each pixel.
};

// Reads an ICON resource of 256 colors.
IconImage parseIcon(std::span<const std::uint8_t> data);

// A black and white mouse pointer.
struct PointerImage {
    enum class Pixel : std::uint8_t { transparent, black, white };

    int width = 0;
    int height = 0;
    int hotX = 0;
    int hotY = 0;
    std::vector<Pixel> pixels;
};

// Reads a CURSOR resource (not the GROUP_CURSOR that refers to it).
PointerImage parsePointer(std::span<const std::uint8_t> data);

// A DIALOG resource, whose positions the game replaces by its own.
struct DialogTemplate {
    struct Control {
        enum class Type { button, edit, text, list, scrollBar, comboBox, other };

        Type type = Type::other;
        std::uint32_t id = 0;
        std::uint32_t style = 0;
        std::string text;  // Latin-1; others become '?'.
    };
    std::string title;
    std::vector<Control> controls;
};

DialogTemplate parseDialog(std::span<const std::uint8_t> data);

// A MENU resource. '&' comes before the letter that chooses an entry.
struct MenuEntry {
    std::string text;  // Empty for a separator.
    std::uint32_t id = 0;
    std::vector<MenuEntry> entries;
    bool enabled = true;
    bool checked = false;
};

std::vector<MenuEntry> parseMenu(std::span<const std::uint8_t> data);

// A string of the tables of a PE file; empty if there is none.
std::string findPeString(std::span<const std::uint8_t> file, std::uint32_t id);

}  // namespace minigolf
