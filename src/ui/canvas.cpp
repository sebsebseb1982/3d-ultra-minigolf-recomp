#include "ui/canvas.hpp"

#include <algorithm>
#include <array>
#include <cmath>

namespace minigolf::ui {
namespace {

std::uint32_t toPixel(const Color& color) {
    return 0xff000000U | std::uint32_t{color.blue} << 16 | std::uint32_t{color.green} << 8 |
           color.red;
}

std::array<std::uint32_t, 256> toPixels(const Palette& palette) {
    std::array<std::uint32_t, 256> colors{};
    std::transform(palette.begin(), palette.end(), colors.begin(), toPixel);
    return colors;
}

std::uint32_t blend(std::uint32_t below, std::uint32_t above, std::uint32_t coverage) {
    std::uint32_t result = 0xff000000U;
    for (int shift = 0; shift < 24; shift += 8) {
        const std::uint32_t from = below >> shift & 0xff;
        const std::uint32_t to = above >> shift & 0xff;
        result |= (from * (255 - coverage) + to * coverage + 127) / 255 << shift;
    }
    return result;
}

}  // namespace

void Canvas::fill(const Rect& area, const Color& color) {
    const std::uint32_t pixel = toPixel(color);
    for (int y = area.y; y < area.y + area.height; ++y) {
        for (int x = area.x; x < area.x + area.width; ++x) {
            setPixel(x, y, pixel);
        }
    }
}

void Canvas::frame(const Rect& area, const Color& topLeft, const Color& bottomRight) {
    fill({area.x, area.y, area.width, 1}, topLeft);
    fill({area.x, area.y, 1, area.height}, topLeft);
    fill({area.x, area.y + area.height - 1, area.width, 1}, bottomRight);
    fill({area.x + area.width - 1, area.y, 1, area.height}, bottomRight);
}

void Canvas::tile(const IndexedImage& image) {
    int left = (kWidth - image.width) / 2;
    while (left > 0) {
        left -= image.width;
    }
    for (int y = 0; y < kHeight; y += image.height) {
        for (int x = left; x < kWidth; x += image.width) {
            draw(image, {x, y, image.width, image.height});
        }
    }
}

void Canvas::draw(const IndexedImage& image, const Rect& area, int column) {
    const auto colors = toPixels(image.palette);
    const int width = std::min(area.width, image.width - column);
    const int height = std::min(area.height, image.height);
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            const auto source = static_cast<std::size_t>(y * image.width + column + x);
            setPixel(area.x + x, area.y + y, colors[image.pixels[source]]);
        }
    }
}

void Canvas::draw(const PointerImage& image, int x, int y) {
    for (int row = 0; row < image.height; ++row) {
        for (int column = 0; column < image.width; ++column) {
            const auto pixel = image.pixels[static_cast<std::size_t>(row * image.width + column)];
            if (pixel != PointerImage::Pixel::transparent) {
                setPixel(x - image.hotX + column, y - image.hotY + row,
                         pixel == PointerImage::Pixel::white ? 0xffffffffU : 0xff000000U);
            }
        }
    }
}

void Canvas::draw(const engine::Screen& screen, const Palette& palette) {
    const auto colors = toPixels(palette);
    std::transform(screen.pixels().begin(), screen.pixels().end(), pixels_.begin(),
                   [&colors](std::uint8_t pixel) { return colors[pixel]; });
}

void Canvas::drawCentered(const std::vector<std::uint32_t>& pixels, int width, int height) {
    const int left = (kWidth - width) / 2;
    const int top = (kHeight - height) / 2;
    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            setPixel(left + x, top + y,
                     0xff000000U | pixels[static_cast<std::size_t>(y * width + x)]);
        }
    }
}

void Canvas::draw(const IconImage& icon, int x, int y) {
    const IndexedImage& image = icon.image;
    for (int row = 0; row < image.height; ++row) {
        for (int column = 0; column < image.width; ++column) {
            const auto index = static_cast<std::size_t>(row * image.width + column);
            if (icon.opaque[index]) {
                fill({x + column, y + row, 1, 1}, image.palette[image.pixels[index]]);
            }
        }
    }
}

void Canvas::text(const engine::TrueTypeFont& font, int size, const Color& color,
                  const Rect& area, Align align, std::string_view text, const Rect& clip) {
    const int spare = area.width - font.width(text, size);
    float pen = static_cast<float>(area.x);
    if (align != Align::left) {
        pen += static_cast<float>(align == Align::center ? spare / 2 : spare);
    }
    const int line = font.ascent(size) + font.descent(size);
    const int base = area.y + (area.height - line) / 2 + font.ascent(size);
    const std::uint32_t pixel = toPixel(color);
    for (const char character : text) {
        const auto& glyph = font.glyph(character, size);
        const int left = static_cast<int>(std::lround(pen)) + glyph.left;
        for (int row = 0; row < glyph.height; ++row) {
            for (int column = 0; column < glyph.width; ++column) {
                const int x = left + column;
                const int y = base - glyph.top + row;
                const std::uint8_t coverage =
                    glyph.coverage[static_cast<std::size_t>(row * glyph.width + column)];
                if (coverage != 0 && clip.contains(x, y) && x >= 0 && y >= 0 && x < kWidth &&
                    y < kHeight) {
                    auto& below = pixels_[static_cast<std::size_t>(y * kWidth + x)];
                    below = blend(below, pixel, coverage);
                }
            }
        }
        pen += glyph.advance;
    }
}

}  // namespace minigolf::ui
