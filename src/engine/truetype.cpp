#include "engine/truetype.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <stdexcept>

namespace minigolf::engine {
namespace {

using Bytes = std::span<const std::uint8_t>;

constexpr int kSamples = 4;  // Per pixel, in each direction.
constexpr int kCurveSteps = 6;
constexpr int kDeepestGlyph = 5;
constexpr int kLargestSize = 512;

Bytes slice(Bytes data, std::size_t offset, std::size_t size) {
    if (offset > data.size() || size > data.size() - offset) {
        throw std::runtime_error("Truncated TrueType font");
    }
    return data.subspan(offset, size);
}
std::uint32_t u16(Bytes data, std::size_t offset) {
    const Bytes bytes = slice(data, offset, 2);
    return std::uint32_t{bytes[0]} << 8 | bytes[1];
}
int i16(Bytes data, std::size_t offset) {
    return static_cast<std::int16_t>(u16(data, offset));
}
std::uint32_t u32(Bytes data, std::size_t offset) {
    return u16(data, offset) << 16 | u16(data, offset + 2);
}

// The characters 0x80 to 0x9f of Windows-1252.
constexpr std::array<std::uint16_t, 32> kWindowsCharacters = {
    0x20ac, 0x81,   0x201a, 0x192,  0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160,
    0x2039, 0x152,  0x8d,   0x17d,  0x8f,   0x90,   0x2018, 0x2019, 0x201c, 0x201d, 0x2022,
    0x2013, 0x2014, 0x2dc,  0x2122, 0x161,  0x203a, 0x153,  0x9d,   0x17e, 0x178};

}  // namespace

TrueTypeFont::TrueTypeFont(std::vector<std::uint8_t> file) : file_(std::move(file)) {
    const Bytes head = table("head");
    const Bytes header = table("hhea");
    unitsPerEm_ = static_cast<float>(std::max(u16(head, 18), 1U));
    longLocations_ = u16(head, 50) != 0;
    ascender_ = i16(header, 4);
    descender_ = i16(header, 6);
    metricCount_ = u16(header, 34);
    metrics_ = table("hmtx");
    locations_ = table("loca");
    glyphs_ = table("glyf");
    slice(metrics_, 0, std::size_t{std::max(metricCount_, 1U)} * 4);

    const Bytes maps = table("cmap");
    for (std::uint32_t index = 0; index < u16(maps, 2); ++index) {
        const std::size_t record = 4 + std::size_t{index} * 8;
        const std::size_t offset = u32(maps, record + 4);
        if (u16(maps, record) == 3 && u16(maps, offset) == 4) {
            characters_ = slice(maps, offset, u16(maps, offset + 2));
            symbols_ = u16(maps, record + 2) == 0;
        }
    }
    if (characters_.empty()) {
        throw std::runtime_error("TrueType font without Windows characters");
    }
}

Bytes TrueTypeFont::table(const char* tag) const {
    const Bytes file(file_);
    for (std::uint32_t index = 0; index < u16(file, 4); ++index) {
        const Bytes record = slice(file, 12 + std::size_t{index} * 16, 16);
        if (std::memcmp(record.data(), tag, 4) == 0) {
            return slice(file, u32(record, 8), u32(record, 12));
        }
    }
    throw std::runtime_error(std::string("TrueType font without table ") + tag);
}

std::uint32_t TrueTypeFont::glyphIndex(std::uint32_t character) const {
    const std::size_t doubled = u16(characters_, 6);  // Twice the number of segments.
    const std::size_t ends = 14;
    const std::size_t starts = ends + doubled + 2;
    const std::size_t deltas = starts + doubled;
    const std::size_t offsets = deltas + doubled;
    for (std::size_t segment = 0; segment < doubled; segment += 2) {
        if (character > u16(characters_, ends + segment)) {
            continue;
        }
        const std::uint32_t start = u16(characters_, starts + segment);
        if (character < start) {
            return 0;
        }
        const std::uint32_t delta = u16(characters_, deltas + segment);
        const std::uint32_t offset = u16(characters_, offsets + segment);
        if (offset == 0) {
            return (character + delta) & 0xffff;
        }
        const std::uint32_t glyph =
            u16(characters_, offsets + segment + offset + std::size_t{character - start} * 2);
        return glyph == 0 ? 0 : (glyph + delta) & 0xffff;
    }
    return 0;
}

void TrueTypeFont::addOutline(std::uint32_t index, std::vector<Contour>& contours,
                              int depth) const {
    const auto location = [this](std::size_t entry) {
        return longLocations_ ? std::size_t{u32(locations_, entry * 4)}
                              : std::size_t{u16(locations_, entry * 2)} * 2;
    };
    const std::size_t begin = location(index);
    const std::size_t end = location(std::size_t{index} + 1);
    if (end <= begin || depth > kDeepestGlyph) {
        return;
    }
    const Bytes data = slice(glyphs_, begin, end - begin);
    const int contourCount = i16(data, 0);
    std::size_t position = 10;
    if (contourCount < 0) {  // Made of other glyphs.
        std::uint32_t flags = 0;
        do {
            flags = u16(data, position);
            const std::uint32_t part = u16(data, position + 2);
            position += 4;
            float x = 0;
            float y = 0;
            const bool words = (flags & 1) != 0;
            if ((flags & 2) != 0) {
                x = static_cast<float>(words ? i16(data, position)
                                             : static_cast<std::int8_t>(slice(data, position, 1)[0]));
                y = static_cast<float>(
                    words ? i16(data, position + 2)
                          : static_cast<std::int8_t>(slice(data, position + 1, 1)[0]));
            }
            position += words ? 4 : 2;
            std::array<float, 4> matrix = {1, 0, 0, 1};
            const auto scale = [&](std::size_t entry) {
                return static_cast<float>(i16(data, position + entry * 2)) / 16384;
            };
            if ((flags & 0x08) != 0) {
                matrix = {scale(0), 0, 0, scale(0)};
                position += 2;
            } else if ((flags & 0x40) != 0) {
                matrix = {scale(0), 0, 0, scale(1)};
                position += 4;
            } else if ((flags & 0x80) != 0) {
                matrix = {scale(0), scale(1), scale(2), scale(3)};
                position += 8;
            }
            const std::size_t first = contours.size();
            addOutline(part, contours, depth + 1);
            for (std::size_t added = first; added < contours.size(); ++added) {
                for (Point& point : contours[added]) {
                    point = {point.x * matrix[0] + point.y * matrix[2] + x,
                             point.x * matrix[1] + point.y * matrix[3] + y};
                }
            }
        } while ((flags & 0x20) != 0);
        return;
    }

    std::vector<std::size_t> ends;
    for (int contour = 0; contour < contourCount; ++contour, position += 2) {
        ends.push_back(u16(data, position));
    }
    position += 2 + u16(data, position);  // Instructions.
    const std::size_t count = ends.empty() ? 0 : ends.back() + 1;
    std::vector<std::uint8_t> flags;
    while (flags.size() < count) {
        const std::uint8_t flag = slice(data, position++, 1)[0];
        flags.push_back(flag);
        if ((flag & 8) != 0) {
            flags.insert(flags.end(), slice(data, position++, 1)[0], flag);
        }
    }
    flags.resize(count);
    std::vector<Point> points(count);
    const auto readCoordinates = [&](int shortFlag, int sameFlag, float Point::*member) {
        int value = 0;
        for (std::size_t point = 0; point < count; ++point) {
            if ((flags[point] & shortFlag) != 0) {
                const int delta = slice(data, position++, 1)[0];
                value += (flags[point] & sameFlag) != 0 ? delta : -delta;
            } else if ((flags[point] & sameFlag) == 0) {
                value += i16(data, position);
                position += 2;
            }
            points[point].*member = static_cast<float>(value);
        }
    };
    readCoordinates(2, 16, &Point::x);
    readCoordinates(4, 32, &Point::y);

    std::size_t first = 0;
    for (const std::size_t last : ends) {
        if (last < first || last >= count) {
            break;
        }
        const std::size_t size = last - first + 1;
        const auto middle = [](Point a, Point b) {
            return Point{(a.x + b.x) / 2, (a.y + b.y) / 2};
        };
        const auto onCurve = [&](std::size_t point) {
            return (flags[first + point % size] & 1) != 0;
        };
        const auto at = [&](std::size_t point) { return points[first + point % size]; };
        // Starts on the curve; two successive control points imply one between.
        Contour contour;
        std::size_t start = 0;
        while (start < size && !onCurve(start)) {
            ++start;
        }
        Point pen = start < size ? at(start) : middle(at(0), at(size - 1));
        start = start < size ? start : size - 1;
        contour.push_back(pen);
        for (std::size_t step = 1; step <= size; ++step) {
            const std::size_t point = start + step;
            if (onCurve(point)) {
                pen = at(point);
                contour.push_back(pen);
                continue;
            }
            const Point control = at(point);
            const bool curveEnds = onCurve(point + 1);
            const Point target = curveEnds ? at(point + 1) : middle(control, at(point + 1));
            for (int part = 1; part <= kCurveSteps; ++part) {
                const float t = static_cast<float>(part) / kCurveSteps;
                const float s = 1 - t;
                contour.push_back({s * s * pen.x + 2 * s * t * control.x + t * t * target.x,
                                   s * s * pen.y + 2 * s * t * control.y + t * t * target.y});
            }
            pen = target;
            if (curveEnds) {
                ++step;
            }
        }
        contours.push_back(std::move(contour));
        first = last + 1;
    }
}

TrueTypeFont::Glyph TrueTypeFont::rasterize(std::uint32_t index, int size) const {
    const float scale = static_cast<float>(size) / unitsPerEm_;
    Glyph glyph;
    const std::uint32_t metric = std::min(index, std::max(metricCount_, 1U) - 1);
    glyph.advance = static_cast<float>(u16(metrics_, std::size_t{metric} * 4)) * scale;
    std::vector<Contour> contours;
    addOutline(index, contours, 0);
    float left = 1e9F;
    float right = -1e9F;
    float bottom = 1e9F;
    float top = -1e9F;
    for (Contour& contour : contours) {
        for (Point& point : contour) {
            point = {point.x * scale, point.y * scale};
            left = std::min(left, point.x);
            right = std::max(right, point.x);
            bottom = std::min(bottom, point.y);
            top = std::max(top, point.y);
        }
    }
    if (contours.empty() || right - left > 4 * kLargestSize || top - bottom > 4 * kLargestSize) {
        return glyph;
    }
    glyph.left = static_cast<int>(std::floor(left));
    glyph.top = static_cast<int>(std::ceil(top));
    glyph.width = static_cast<int>(std::ceil(right)) - glyph.left;
    glyph.height = glyph.top - static_cast<int>(std::floor(bottom));
    std::vector<int> counts(static_cast<std::size_t>(glyph.width) *
                            static_cast<std::size_t>(glyph.height));
    for (int row = 0; row < glyph.height * kSamples; ++row) {
        const float y =
            static_cast<float>(glyph.top) - (static_cast<float>(row) + 0.5F) / kSamples;
        struct Crossing {
            float x;
            int direction;
        };
        std::vector<Crossing> crossings;
        for (const Contour& contour : contours) {
            for (std::size_t point = 0; point < contour.size(); ++point) {
                const Point& a = contour[point];
                const Point& b = contour[(point + 1) % contour.size()];
                if ((a.y <= y) != (b.y <= y)) {
                    crossings.push_back({a.x + (y - a.y) * (b.x - a.x) / (b.y - a.y),
                                         a.y <= y ? 1 : -1});
                }
            }
        }
        std::sort(crossings.begin(), crossings.end(),
                  [](const Crossing& a, const Crossing& b) { return a.x < b.x; });
        int winding = 0;
        std::size_t next = 0;
        for (int column = 0; column < glyph.width * kSamples; ++column) {
            const float x =
                static_cast<float>(glyph.left) + (static_cast<float>(column) + 0.5F) / kSamples;
            for (; next < crossings.size() && crossings[next].x <= x; ++next) {
                winding += crossings[next].direction;
            }
            if (winding != 0) {
                ++counts[static_cast<std::size_t>(row / kSamples * glyph.width +
                                                  column / kSamples)];
            }
        }
    }
    for (const int count : counts) {
        glyph.coverage.push_back(static_cast<std::uint8_t>(count * 255 / (kSamples * kSamples)));
    }
    return glyph;
}

const TrueTypeFont::Glyph& TrueTypeFont::glyph(char character, int size) const {
    size = std::clamp(size, 1, kLargestSize);
    const std::pair key(character, size);
    const auto found = cache_.find(key);
    if (found != cache_.end()) {
        return found->second;
    }
    std::uint32_t code = static_cast<std::uint8_t>(character);
    if (symbols_) {
        code += 0xf000;
    } else if (code >= 0x80 && code < 0xa0) {
        code = kWindowsCharacters[code - 0x80];
    }
    return cache_.emplace(key, rasterize(glyphIndex(code), size)).first->second;
}

int TrueTypeFont::width(std::string_view text, int size) const {
    float total = 0;
    for (const char character : text) {
        total += glyph(character, size).advance;
    }
    return static_cast<int>(std::lround(total));
}

int TrueTypeFont::ascent(int size) const {
    return static_cast<int>(std::ceil(static_cast<float>(ascender_ * size) / unitsPerEm_));
}

int TrueTypeFont::descent(int size) const {
    return static_cast<int>(std::ceil(static_cast<float>(-descender_ * size) / unitsPerEm_));
}

}  // namespace minigolf::engine
