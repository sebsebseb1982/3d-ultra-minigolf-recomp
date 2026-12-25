#include "ui/signs.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

namespace minigolf::ui {
namespace {

// The pictures of a button, in the order of the files of the game.
enum State { normal, disabled, withFocus, down, downWithFocus };
constexpr int kStates = 5;

constexpr Color kNavy{33, 57, 107};  // Of the words on the sign of the preferences.
constexpr Color kCyan{8, 231, 247};  // The same, with the focus.
constexpr Color kCrimson{156, 0, 24};
constexpr Color kBlack{8, 8, 8};
constexpr Color kWhite{250, 250, 250};
constexpr Color kYellow{255, 231, 66};
constexpr Color kDarkGrass{0, 33, 8};  // Of the shadows on the lawn.

Color mix(const Color& from, const Color& to, float amount) {
    const auto channel = [amount](std::uint8_t a, std::uint8_t b) {
        const float value = static_cast<float>(a) + (static_cast<float>(b) - a) * amount;
        return static_cast<std::uint8_t>(std::lround(std::clamp(value, 0.0F, 255.0F)));
    };
    return {channel(from.red, to.red), channel(from.green, to.green),
            channel(from.blue, to.blue)};
}

// The buttons of the original are lighter with the focus, darker when pressed.
Color lit(const Color& color, int state) {
    switch (state) {
        case withFocus: return mix(color, {255, 255, 255}, 0.4F);
        case down:
        case downWithFocus: return mix(color, {0, 0, 0}, 0.4F);
        default: return color;
    }
}

float ramp(float value, float width) { return std::clamp(value / width, 0.0F, 1.0F); }

IndexedImage blank(int width, int height) {
    IndexedImage image;
    image.width = width;
    image.height = height;
    image.colors.resize(static_cast<std::size_t>(width) * static_cast<std::size_t>(height));
    return image;
}

Color& at(IndexedImage& image, int x, int y) {
    return image.colors[static_cast<std::size_t>(y * image.width + x)];
}

Color colorOf(const IndexedImage& image, int x, int y) {
    return image.color(static_cast<std::size_t>(y * image.width + x));
}

void copy(const IndexedImage& from, const Rect& area, IndexedImage& to, int left, int top) {
    for (int y = 0; y < area.height; ++y) {
        for (int x = 0; x < area.width; ++x) {
            const int column = area.x + x;
            const int row = area.y + y;
            if (column >= 0 && row >= 0 && column < from.width && row < from.height) {
                at(to, left + x, top + y) = colorOf(from, column, row);
            }
        }
    }
}

IndexedImage part(const IndexedImage& image, const Rect& area) {
    IndexedImage result = blank(area.width, area.height);
    copy(image, area, result, 0, 0);
    return result;
}

// Paints a shape with smooth edges: cover(x, y) tells how much of a point is
// covered, from 0 to 1, and shade(x, y) its color.
template <typename Cover, typename Shade>
void paint(IndexedImage& image, const Rect& area, const Cover& cover, const Shade& shade) {
    constexpr int kSamples = 4;
    for (int y = std::max(area.y, 0); y < std::min(area.y + area.height, image.height); ++y) {
        for (int x = std::max(area.x, 0); x < std::min(area.x + area.width, image.width); ++x) {
            float total = 0;
            for (int sample = 0; sample < kSamples * kSamples; ++sample) {
                const auto column = static_cast<float>(sample % kSamples);
                const auto row = static_cast<float>(sample / kSamples);
                total += cover(static_cast<float>(x) + (column + 0.5F) / kSamples,
                               static_cast<float>(y) + (row + 0.5F) / kSamples);
            }
            if (total > 0) {
                Color& color = at(image, x, y);
                color = mix(color, shade(static_cast<float>(x), static_cast<float>(y)),
                            total / (kSamples * kSamples));
            }
        }
    }
}

struct Ellipse {
    float x, y, halfWidth, halfHeight;
    float angle = 0;  // Clockwise, in degrees.

    // Below 1 inside. Also gives the height in the ellipse, from -1 to 1.
    float distance(float px, float py, float* height = nullptr) const {
        const float turn = angle * std::numbers::pi_v<float> / 180;
        const float across = (px - x) * std::cos(turn) + (py - y) * std::sin(turn);
        const float along = (py - y) * std::cos(turn) - (px - x) * std::sin(turn);
        if (height != nullptr) {
            *height = along / halfHeight;
        }
        return std::hypot(across / halfWidth, along / halfHeight);
    }
    Rect bounds() const {
        const float side = std::max(halfWidth, halfHeight) + 2;
        return {static_cast<int>(x - side), static_cast<int>(y - side),
                static_cast<int>(2 * side), static_cast<int>(2 * side)};
    }
    auto cover() const {
        return [*this](float px, float py) { return distance(px, py) <= 1 ? 1.0F : 0.0F; };
    }
};

struct Lettering {
    float x, y;    // Of the middle of the capitals.
    int size;      // The most it can be.
    float width;   // Smaller or narrower letters are used to fit in it.
    Align align = Align::center;
    float angle = 0;   // Clockwise, in degrees.
    float dance = 0;   // How far from the line the letters are, one after the other.
};

// Letters are drawn from larger ones, to be turned and narrowed smoothly.
constexpr int kEnlarged = 4;

float widthOf(const engine::TrueTypeFont& font, const std::string& text, int size) {
    return static_cast<float>(font.width(text, size * kEnlarged)) / kEnlarged;
}

void letter(IndexedImage& image, const engine::TrueTypeFont& font, const std::string& text,
            const Lettering& place, const Color& color, float dx = 0, float dy = 0) {
    constexpr float kNarrowest = 0.8F;
    constexpr float kCapitalHeight = 0.72F;
    if (text.empty()) {
        return;
    }
    int size = place.size;
    while (size > 6 && widthOf(font, text, size) * kNarrowest > place.width) {
        --size;
    }
    const float full = widthOf(font, text, size);
    const float squeeze = std::min(1.0F, place.width / full);
    const float width = full * squeeze;
    const float turn = place.angle * std::numbers::pi_v<float> / 180;
    const float cosine = std::cos(turn);
    const float sine = std::sin(turn);
    float pen = place.align == Align::left     ? 0
                : place.align == Align::center ? -width / 2
                                               : -width;
    const float base = static_cast<float>(size) * kCapitalHeight / 2;
    int index = 0;
    for (const char character : text) {
        const auto& glyph = font.glyph(character, size * kEnlarged);
        const float shift = index++ % 2 == 0 ? -place.dance : place.dance;
        const auto cover = [&](float px, float py) {
            const float x = px - place.x - dx;
            const float y = py - place.y - dy;
            const float across = (x * cosine + y * sine - pen) / squeeze * kEnlarged;
            const float along = (y * cosine - x * sine - base - shift) * kEnlarged;
            const int column = static_cast<int>(std::floor(across)) - glyph.left;
            const int row = static_cast<int>(std::floor(along)) + glyph.top;
            if (column < 0 || row < 0 || column >= glyph.width || row >= glyph.height) {
                return 0.0F;
            }
            return static_cast<float>(
                       glyph.coverage[static_cast<std::size_t>(row * glyph.width + column)]) /
                   255;
        };
        const float advance = glyph.advance / kEnlarged * squeeze;
        const float middle = pen + advance / 2;
        const int reach = size + 4;
        paint(image,
              {static_cast<int>(place.x + dx + middle * cosine) - reach,
               static_cast<int>(place.y + dy + middle * sine) - reach, 2 * reach, 2 * reach},
              cover, [&color](float, float) { return color; });
        pen += advance;
    }
}

struct PlateColors {
    Color top, middle, bottom, edge;
};
// Of the title of the options of the original.
constexpr PlateColors kTurquoise{{24, 231, 231}, {16, 165, 165}, {33, 115, 107}, {57, 66, 66}};
// An oval plate, seen from slightly above.
void paintPlate(IndexedImage& image, const Ellipse& plate, int state,
                const PlateColors& colors = kTurquoise) {
    constexpr int kThickness = 4;
    for (int depth = kThickness; depth > 0; --depth) {
        Ellipse edge = plate;
        edge.x += static_cast<float>(depth) * 0.5F;
        edge.y += static_cast<float>(depth);
        paint(image, edge.bounds(), edge.cover(),
              [&](float, float) { return lit(colors.edge, state); });
    }
    paint(image, plate.bounds(), plate.cover(), [&](float x, float y) {
        float height = 0;
        plate.distance(x, y, &height);
        const Color color = height < 0 ? mix(colors.middle, colors.top, ramp(-height, 0.7F))
                                       : mix(colors.middle, colors.bottom, ramp(height, 0.8F));
        return lit(color, state);
    });
}

// A round metal post, cut where what hides its foot begins: end(x) is that row.
template <typename End>
void paintPost(IndexedImage& image, const Rect& area, const End& end) {
    paint(image, area, [&](float x, float y) { return y < end(x) ? 1.0F : 0.0F; },
          [&](float x, float) {
              const float across = (x - static_cast<float>(area.x)) / static_cast<float>(area.width);
              return mix({41, 41, 49}, {115, 115, 123}, 1 - std::abs(across - 0.3F) * 1.6F);
          });
}

void paintPost(IndexedImage& image, const Rect& area) {
    paintPost(image, area, [&](float) { return static_cast<float>(area.y + area.height); });
}

// Repeatable grain, from -1 to 1.
float noise(int x, int y) {
    std::uint32_t value =
        static_cast<std::uint32_t>(x) * 374761393U + static_cast<std::uint32_t>(y) * 668265263U;
    value = (value ^ value >> 13) * 1274126177U;
    return static_cast<float>((value ^ value >> 16) & 0xffff) / 32767.5F - 1;
}

// The vertical streaks of the painted boards.
float streaks(float x, float y) {
    const auto wave = [y](float position, int seed) {
        const int start = static_cast<int>(std::floor(position));
        const float along = position - static_cast<float>(start);
        const int band = seed + static_cast<int>(std::floor(y / 90 + noise(start, seed)));
        return noise(start, band) * (1 - along) + noise(start + 1, band) * along;
    };
    return 0.6F * wave(x / 11, 100) + 0.4F * wave(x / 3, 200);
}

// The outline of the cream board, every 12 rows from kPanelTop.
constexpr int kPanelTop = 78;
constexpr int kPanelStep = 12;
constexpr std::array<int, 29> kPanelLeft = {96,  87,  85,  92,  106, 113, 122, 129, 134, 142,
                                            146, 151, 155, 158, 159, 158, 157, 154, 152, 148,
                                            145, 142, 139, 137, 136, 137, 141, 157, 172};
constexpr std::array<int, 29> kPanelRight = {271, 325, 371, 414, 439, 537, 537, 537, 537, 537,
                                             537, 537, 537, 537, 537, 537, 537, 537, 537, 537,
                                             535, 533, 531, 528, 525, 522, 516, 509, 467};

float outline(const std::array<int, 29>& edge, float y) {
    const float row = std::clamp((y - kPanelTop) / kPanelStep, 0.0F,
                                 static_cast<float>(edge.size()) - 1.001F);
    const auto index = static_cast<std::size_t>(row);
    const float along = row - static_cast<float>(index);
    return static_cast<float>(edge[index]) * (1 - along) +
           static_cast<float>(edge[index + 1]) * along;
}

float lowerEdge(float x) {
    constexpr std::array<std::array<float, 2>, 9> kPoints = {{
        {140, 392}, {160, 406}, {180, 414}, {213, 420}, {313, 421}, {413, 417}, {463, 414},
        {500, 408}, {520, 398},
    }};
    if (x <= kPoints.front()[0]) {
        return kPoints.front()[1];
    }
    for (std::size_t index = 1; index < kPoints.size(); ++index) {
        const auto& [left, start] = kPoints[index - 1];
        const auto& [right, end] = kPoints[index];
        if (x < right) {
            return start + (end - start) * (x - left) / (right - left);
        }
    }
    // Then the right edge is the limit.
    return kPoints.back()[1];
}

// The round sign: its rim, the board inside, and its shadow on the cream one.
constexpr Ellipse kRoundRim{534, 116, 94, 98};
constexpr Ellipse kRoundShadow{540, 128, 93, 97};
constexpr Ellipse kRoundHole{534.5F, 116, 82.5F, 89};
constexpr Ellipse kRoundBoard{537.5F, 120.5F, 82, 88};

// Where the bulb is in its original picture and on the sign.
constexpr Ellipse kBulbGlass{26, 22, 21, 21};
constexpr Rect kBulbPart{2, 0, 48, 46};

// The switch and its two words, in the picture of the announcer.
constexpr Rect kSwitchPart{17, 25, 101, 22};
constexpr Rect kSwitchOnly{48, 25, 38, 22};

// How much a point of that picture hides the board behind the switch, whose
// colors go from one to the other.
float switchCover(const Color& color) {
    constexpr std::array<float, 3> kFrom = {196, 176, 128};
    constexpr std::array<float, 3> kAlong = {30, 34, 20};
    const std::array<float, 3> offset = {static_cast<float>(color.red) - kFrom[0],
                                         static_cast<float>(color.green) - kFrom[1],
                                         static_cast<float>(color.blue) - kFrom[2]};
    float place = 0;
    float length = 0;
    for (std::size_t index = 0; index < 3; ++index) {
        place += offset[index] * kAlong[index];
        length += kAlong[index] * kAlong[index];
    }
    place = std::clamp(place / length, 0.0F, 1.0F);
    const float distance =
        std::hypot(offset[0] - place * kAlong[0], offset[1] - place * kAlong[1],
                   offset[2] - place * kAlong[2]);
    return ramp(distance - 14, 28);
}

constexpr int kLabelSize = 14;
constexpr int kLabelGap = 16;  // Before a switch on the grass.
constexpr int kPlateWidth = 112;
constexpr float kPlateHalf = 9;  // Of its height.

struct SignStyle {
    PlateColors plate;
    PlateColors focused;  // White would make them too pale for the words.
    Color words;
    Color shadow;
};

// Turquoise like the title of the options, orange like the putting practice,
// red like the arrows.
const SignStyle& styleOf(SignColor color) {
    static constexpr SignStyle kTurquoiseSign{
        kTurquoise,
        {{99, 247, 247}, {41, 198, 198}, {41, 148, 140}, {90, 107, 107}},
        kWhite,
        {8, 74, 82}};
    static constexpr SignStyle kOrangeSign{
        {{239, 132, 49}, {214, 99, 33}, {165, 66, 16}, {74, 33, 16}},
        {{255, 173, 74}, {247, 132, 41}, {214, 99, 24}, {115, 57, 33}},
        kYellow,
        {74, 33, 16}};
    static constexpr SignStyle kRedSign{
        {{231, 49, 49}, {189, 16, 24}, {123, 0, 16}, {57, 8, 8}},
        {{255, 115, 99}, {231, 57, 49}, {181, 24, 33}, {99, 24, 24}},
        kWhite,
        {66, 0, 8}};
    switch (color) {
        case SignColor::orange: return kOrangeSign;
        case SignColor::red: return kRedSign;
        case SignColor::turquoise: break;
    }
    return kTurquoiseSign;
}

struct WordSize {
    int size;
    float width;
};

// A plate with its words.
void paintSign(IndexedImage& image, const engine::TrueTypeFont& font, const Ellipse& plate,
               SignColor color, const std::string& text, const WordSize& words, int state) {
    const SignStyle& style = styleOf(color);
    const bool focused = state == withFocus;
    paintPlate(image, plate, focused ? normal : state, focused ? style.focused : style.plate);
    const Lettering place{plate.x,       plate.y + 1,   words.size,
                          words.width,   Align::center, plate.angle};
    const std::string capital = capitals(text);
    letter(image, font, capital, place, style.shadow, 1, 1);
    letter(image, font, capital, place, focused ? kWhite : lit(style.words, state));
}

// A star with long and short rays.
void paintStar(IndexedImage& image, float centerX, float centerY, int state) {
    const auto star = [&](float shift) {
        return [=](float x, float y) {
            constexpr int kRays = 8;
            const float dx = x - centerX - shift;
            const float dy = y - centerY - shift;
            const float turn = (std::atan2(dy, dx) / (2 * std::numbers::pi_v<float>) + 1) * kRays;
            const auto ray = static_cast<int>(std::lround(turn));
            const float aside = std::abs(turn - static_cast<float>(ray)) * 2;
            const float point = ray % 2 == 0 ? 14.0F : 9.0F;
            constexpr float kHollow = 3;
            const float edge = kHollow * point / (kHollow + (point - kHollow) * aside);
            return std::hypot(dx, dy) <= edge ? 1.0F : 0.0F;
        };
    };
    const Rect area = Ellipse{centerX, centerY, 15, 15}.bounds();
    paint(image, area, star(1.5F), [](float, float) { return Color{74, 33, 16}; });
    paint(image, area, star(0), [&](float, float) { return lit(kYellow, state); });
}

// Bulbs along the upper edge of a plate, of which the first ones are lit.
void paintBulbs(IndexedImage& image, const Ellipse& plate, int count, int lighted, float step,
                int state) {
    for (int index = 0; index < count; ++index) {
        const bool on = index < lighted;
        const float across = (static_cast<float>(index) - static_cast<float>(count - 1) / 2) * step;
        const float up = -plate.halfHeight *
                         std::sqrt(1 - across * across / (plate.halfWidth * plate.halfWidth));
        const float turn = plate.angle * std::numbers::pi_v<float> / 180;
        const Ellipse bulb{plate.x + across * std::cos(turn) - up * std::sin(turn),
                           plate.y + across * std::sin(turn) + up * std::cos(turn), 3.6F, 3.6F};
        if (on) {
            const Ellipse glow{bulb.x, bulb.y, 7, 7};
            paint(image, glow.bounds(),
                  [&](float x, float y) { return 0.7F * ramp(1 - glow.distance(x, y), 0.6F); },
                  [](float, float) { return Color{255, 247, 165}; });
        }
        const Ellipse socket{bulb.x + 0.7F, bulb.y + 0.9F, 4, 4};
        paint(image, socket.bounds(), socket.cover(),
              [](float, float) { return Color{66, 41, 33}; });
        paint(image, bulb.bounds(), bulb.cover(), [&](float x, float y) {
            const float shine = ramp(std::hypot(x - bulb.x + 1.5F, y - bulb.y + 1.5F), 4.5F);
            return lit(on ? mix({255, 255, 247}, {255, 214, 57}, shine)
                          : mix({206, 206, 198}, {107, 99, 99}, shine),
                       state == withFocus ? normal : state);
        });
    }
}

// Paints the five pictures of a button over what is behind it.
template <typename Painter>
IndexedImage makeButton(const IndexedImage& behind, const Rect& area, const Painter& painter) {
    IndexedImage result = blank(area.width * kStates, area.height);
    for (int state = 0; state < kStates; ++state) {
        IndexedImage picture = part(behind, area);
        painter(picture, state);
        copy(picture, {0, 0, area.width, area.height}, result, state * area.width, 0);
    }
    return result;
}

// Cuts a text between its words.
std::vector<std::string> cutLines(const engine::TrueTypeFont& font, const std::string& text,
                                  int size, float width) {
    std::vector<std::string> lines(1);
    for (std::size_t start = 0; start < text.size();) {
        const std::size_t end = std::min(text.find(' ', start), text.size());
        const std::string word = text.substr(start, end - start);
        std::string& line = lines.back();
        if (line.empty() || widthOf(font, line + ' ' + word, size) <= width) {
            line += (line.empty() ? "" : " ") + word;
        } else {
            lines.push_back(word);
        }
        start = end + 1;
    }
    return lines;
}

constexpr std::array<const char*, 4> kBalls = {"SIRED", "SIBLUE", "SIYELLOW", "SIWHITE"};

// The window of the names, without what is written and laid on it.
IndexedImage emptyLawn(const Assets& assets) {
    IndexedImage result = part(assets.image("SIBACK2"), {0, 0, Lawn::kWidth, Lawn::kHeight});
    // The balls are not there when their color is taken.
    constexpr std::array<int, 4> kPlaces = {92, 175, 257, 339};
    constexpr int kSide = Lawn::kBallSide;
    for (std::size_t index = 0; index < kBalls.size(); ++index) {
        copy(assets.image(kBalls[index]), {disabled * kSide, 0, kSide, kSide}, result,
             kPlaces[index], Lawn::kBallTop);
    }
    // Nothing covers the sky at its right edge.
    constexpr int kEdge = 4;
    const IndexedImage original = result;
    for (int y = 0; y < Lawn::kBallTop; ++y) {
        Color sky = colorOf(original, Lawn::kWidth - 1, y);
        int count = 1;
        for (int row = std::max(y - 2, 0); row <= std::min(y + 2, Lawn::kBallTop - 1); ++row) {
            for (int x = Lawn::kWidth - kEdge; x < Lawn::kWidth; ++x) {
                sky = mix(sky, colorOf(original, x, row), 1.0F / static_cast<float>(++count));
            }
        }
        for (int x = 0; x < Lawn::kWidth; ++x) {
            at(result, x, y) = sky;
        }
    }
    return result;
}

void label(IndexedImage& image, const engine::TrueTypeFont& font, const std::string& text,
           float width, int state) {
    const bool focused = state == withFocus || state == downWithFocus;
    const Color color = state == disabled ? Color{165, 156, 125} : focused ? kCyan : kNavy;
    letter(image, font, text,
           {2, static_cast<float>(image.height) / 2, kLabelSize, width - 4, Align::left}, color);
}

}  // namespace

std::string capitals(std::string text) {
    for (char& character : text) {
        const auto code = static_cast<unsigned char>(character);
        const bool accented = code >= 0xe0 && code != 0xf7 && code != 0xff;
        if ((code >= 'a' && code <= 'z') || accented) {
            character = static_cast<char>(code - 0x20);
        }
    }
    return text;
}

IndexedImage paintEnhancementsSign(const Assets& assets, const std::string& text) {
    const IndexedImage& board = assets.image("PRBACK");
    return makeButton(board, kEnhancementsSign, [&](IndexedImage& picture, int state) {
        constexpr Ellipse kPlate{93, 30, 89, 22, -5};
        paintPost(picture, {86, 40, 14, 40});
        paintPlate(picture, kPlate, state);
        const Lettering place{kPlate.x, kPlate.y, 19, 142, Align::center, kPlate.angle, 0.7F};
        const std::string words = capitals(text);
        letter(picture, assets.signFont(), words, place, {8, 74, 82}, 1.5F, 1.5F);
        letter(picture, assets.signFont(), words, place, lit(kWhite, state));
    });
}

IndexedImage paintSkillSign(const Assets& assets, game::Skill skill, const std::string& text) {
    const SignColor color = skill == game::Skill::human ? SignColor::turquoise : SignColor::orange;
    return makeButton(assets.image("SIBACK2"), kSkillSign, [&](IndexedImage& picture, int state) {
        constexpr Ellipse kPlate{55, 32, 51, 17, -6};
        paintPost(picture, {70, 40, 6, 22});  // Down to the dark of the hole.
        paintStar(picture, 97, 15, state);
        paintSign(picture, assets.signFont(), kPlate, color, text, {15, 84}, state);
        paintBulbs(picture, kPlate, game::kSkills - 1, static_cast<int>(skill), 18, state);
    });
}

IndexedImage paintUpdateSign(const Assets& assets, const std::string& text) {
    return makeButton(assets.image("MMBACK"), kUpdateSign, [&](IndexedImage& picture, int state) {
        constexpr Ellipse kPlate{108, 46, 97, 18, -11};
        constexpr int kBulbs = 7;
        // Down to the upper edge of the beam of the title, which is not level.
        const auto beam = [](float x) { return 83 - 0.184F * (x - 68); };
        paintPost(picture, {59, 58, 8, 28}, beam);
        paintPost(picture, {153, 40, 8, 30}, beam);
        // Its lower rays are behind the plate: none may come out below.
        paintStar(picture, 196, 18, state);
        paintSign(picture, assets.signFont(), kPlate, SignColor::turquoise, text, {16, 164}, state);
        paintBulbs(picture, kPlate, kBulbs, kBulbs, 22, state);
    });
}

IndexedImage paintNetworkSign(const Assets& assets, const std::string& text) {
    return makeButton(assets.image("MMBACK"), kNetworkSign, [&](IndexedImage& picture, int state) {
        constexpr Ellipse kPlate{125, 18, 118, 14};
        paintSign(picture, assets.signFont(), kPlate, SignColor::orange, text, {15, 190}, state);
    });
}

Lawn::Lawn(const Assets& assets, const std::string& title, int sky, int grass)
    : assets_(assets), sky_(sky), background_(blank(kWidth, kHeight + sky + grass)) {
    const IndexedImage scenery = emptyLawn(assets);
    constexpr int kPlainSky = 120;     // This row can be repeated,
    constexpr int kPlainGrass = 229;   // and those from this one, below the hole.
    constexpr int kGrassRows = kHeight - 1 - kPlainGrass;
    for (int y = 0; y < background_.height; ++y) {
        int row = y < kPlainSky ? y : std::max(y - sky, kPlainSky);
        if (row >= kHeight) {  // Up and down again, so that the rows follow each other.
            const int step = (row - kHeight + 1) % (2 * kGrassRows);
            row = kPlainGrass + std::abs(kGrassRows - step);
        }
        copy(scenery, {0, row, kWidth, 1}, background_, 0, y);
    }
    letter(background_, assets.signFont(), capitals(title), {kWidth / 2.0F, 36, 28, kWidth - 40},
           kBlack);
}

int Lawn::write(const std::string& text, int left, int right, int top, int size,
                const Color& color) {
    const engine::TrueTypeFont& font = assets_.signFont();
    const int height = size + 5;
    // As narrow as the same number of lines allows, not to leave a word alone.
    auto width = static_cast<float>(right - left);
    std::vector<std::string> lines = cutLines(font, text, size, width);
    for (;;) {
        constexpr float kStep = 8;
        std::vector<std::string> narrower = cutLines(font, text, size, width - kStep);
        const bool fits = std::all_of(narrower.begin(), narrower.end(), [&](const auto& line) {
            return widthOf(font, line, size) <= width - kStep;
        });
        if (!fits || narrower.size() > lines.size()) {
            break;
        }
        lines = std::move(narrower);
        width -= kStep;
    }
    for (const std::string& line : lines) {
        letter(background_, font, line,
               {static_cast<float>(left + right) / 2, static_cast<float>(top + height / 2), size,
                static_cast<float>(right - left)},
               color);
        top += height;
    }
    return top;
}

void Lawn::writeOnGrass(const std::string& text, int middle, int size) {
    const Lettering place{kWidth / 2.0F, static_cast<float>(middle), size, kWidth - 40};
    letter(background_, assets_.signFont(), text, place, kDarkGrass, 1, 1);
    letter(background_, assets_.signFont(), text, place, kWhite);
}

const IndexedImage& Lawn::sign(const Rect& area, SignColor color, const std::string& text,
                               bool star) {
    signs_.push_back(makeButton(background_, area, [&](IndexedImage& picture, int state) {
        const Ellipse plate{61, 32, 57, 17, -6};
        const Ellipse foot{83, 62, 11, 3};
        const IndexedImage behind = picture;
        paint(picture, foot.bounds(),
              [&](float x, float y) { return 0.6F * foot.cover()(x, y); },
              [](float, float) { return Color{0, 16, 0}; });
        paintPost(picture, {75, 40, 6, 22});
        if (star) {
            paintStar(picture, 108, 15, state);
        }
        paintSign(picture, assets_.signFont(), plate, color, text, {15, 94}, state);
        if (state == disabled) {
            for (std::size_t index = 0; index < picture.colors.size(); ++index) {
                picture.colors[index] = mix(behind.colors[index], picture.colors[index], 0.4F);
            }
        }
    }));
    return signs_.back();
}

Rect Lawn::switchArea(const SwitchTexts& texts, int top) const {
    const auto width = [this](const std::string& text) {
        return static_cast<int>(std::ceil(widthOf(assets_.signFont(), text, kLabelSize)));
    };
    const int whole = std::min(width(texts.label) + kLabelGap + width(capitals(texts.on)) +
                                   kSwitchOnly.width + width(capitals(texts.off)) + 6,
                               kWidth - 20);
    return {(kWidth - whole) / 2, top, whole, kSwitchOnly.height};
}

const IndexedImage& Lawn::switchRow(const Rect& area, const SwitchTexts& texts) {
    const IndexedImage& original = assets_.image("PRANNOUNCER");
    const engine::TrueTypeFont& font = assets_.signFont();
    const int width = original.width / kStates;
    signs_.push_back(makeButton(background_, area, [&](IndexedImage& picture, int state) {
        const Color words = state == withFocus || state == downWithFocus ? kYellow : kWhite;
        const std::string on = capitals(texts.on);
        const std::string off = capitals(texts.off);
        // From the right: a word, the switch, the other word, then the label.
        float right = static_cast<float>(area.width) - 2;
        const auto write = [&](const std::string& text, float room) {
            const Lettering place{right, static_cast<float>(area.height) / 2 - 2, kLabelSize, room,
                                  Align::right};
            letter(picture, font, text, place, kDarkGrass, 1, 1);
            letter(picture, font, text, place, words);
            right -= std::min(widthOf(font, text, kLabelSize), room);
        };
        write(off, right);
        const int left = static_cast<int>(right) - kSwitchOnly.width;
        for (int y = 0; y < kSwitchOnly.height; ++y) {
            for (int x = 0; x < kSwitchOnly.width; ++x) {
                Color color = colorOf(original, state * width + kSwitchOnly.x + x,
                                      kSwitchOnly.y + y);
                float amount = switchCover(color);
                if (color.red > color.blue + 40) {  // Its shadow on the board.
                    color = kDarkGrass;
                    amount *= 0.6F;
                }
                Color& pixel = at(picture, left + x, y);
                pixel = mix(pixel, color, amount);
            }
        }
        right = static_cast<float>(left);
        write(on, right);
        right -= kLabelGap;
        write(texts.label, right);
    }));
    return signs_.back();
}

// The ball and its shadow are what the picture of an empty place does not have.
IndexedImage Lawn::ball(int left, int color) const {
    const IndexedImage& original =
        assets_.image(kBalls.at(static_cast<std::size_t>(color - 1)));
    IndexedImage result = part(background_, moved({left, kBallTop, kBallSide, kBallSide}));
    for (int y = 0; y < kBallSide; ++y) {
        for (int x = 0; x < kBallSide; ++x) {
            const Color pixel = colorOf(original, x, y);
            if (pixel != colorOf(original, disabled * kBallSide + x, y)) {
                at(result, x, y) = pixel;
            }
        }
    }
    return result;
}

IndexedImage Lawn::line(const Rect& area, const std::string& text, int size,
                        const Color& color) const {
    IndexedImage result = part(background_, area);
    letter(result, assets_.signFont(), text,
           {static_cast<float>(area.width) / 2, static_cast<float>(area.height) / 2, size,
            static_cast<float>(area.width - 4)},
           color);
    return result;
}

IndexedImage Lawn::percentage(int value) const {
    IndexedImage result = part(background_, kPercentage);
    letter(result, assets_.signFont(), std::to_string(value) + " %",
           {kPercentage.width / 2.0F, kPercentage.height / 2.0F, 30,
            static_cast<float>(kPercentage.width)},
           kCrimson);
    return result;
}

EnhancementsBoard::EnhancementsBoard(const Assets& assets, const std::string& title,
                                     const std::string& main)
    : assets_(assets),
      background_(part(assets.image("PRBACK"), {0, 0, Canvas::kWidth, Canvas::kHeight})) {
    clearPanel();
    paintRoundSign(main);
    paintTitle(title);
    makeBulb();
}

// Paints the board again, over what the original shows on it.
void EnhancementsBoard::clearPanel() {
    constexpr Color kLight{239, 222, 156};
    constexpr Color kDark{214, 198, 140};
    constexpr Color kShadow{198, 178, 78};
    for (int row = kPanelTop; row < 422; ++row) {
        const auto y = static_cast<float>(row);
        const float left = outline(kPanelLeft, y);
        const float right = outline(kPanelRight, y);
        for (int column = static_cast<int>(left); column < static_cast<int>(right); ++column) {
            const auto x = static_cast<float>(column);
            if (kRoundRim.distance(x, y) < 1) {
                continue;
            }
            const float amount = std::min({ramp(x - left - 2, 3), ramp(right + 1 - x, 2),
                                           ramp(lowerEdge(x) - y, 2)});
            const float darker = ramp(x - 290, 170) * ramp(y - 110, 150);
            Color color = mix(kLight, kDark, darker);
            color = mix(color, kDark, 0.35F * std::max(streaks(x, y), 0.0F));
            color = mix(color, {180, 160, 110}, 0.12F * std::max(-streaks(x + 500, y), 0.0F));
            color = mix(color, kShadow, 0.9F * ramp(1 - kRoundShadow.distance(x, y), 0.03F));
            color = mix(color, {0, 0, 0}, 0.012F * (1 + noise(column, row)));
            Color& pixel = at(background_, column, row);
            pixel = mix(pixel, color, amount);
        }
    }
}

void EnhancementsBoard::paintRoundSign(const std::string& text) {
    constexpr Color kSide{107, 107, 115};
    constexpr Color kBoard{160, 149, 163};
    paint(background_, kRoundHole.bounds(), kRoundHole.cover(),
          [&](float, float) { return kSide; });
    paint(
        background_, kRoundHole.bounds(),
        [](float x, float y) {
            return kRoundHole.distance(x, y) <= 1 && kRoundBoard.distance(x, y) <= 1 ? 1.0F : 0.0F;
        },
        [&](float x, float y) {
            return mix(kBoard, {132, 123, 140}, 0.3F + 0.3F * streaks(x, y));
        });

    // A burst with uneven rays, like the original one.
    constexpr float kX = 537;
    constexpr float kY = 110;
    constexpr std::array<float, 17> kRays = {75, 66, 72, 62, 74, 68, 60, 73, 65,
                                             76, 63, 70, 74, 61, 72, 66, 71};
    constexpr float kHollow = 47;
    paint(
        background_, kRoundHole.bounds(),
        [&](float x, float y) {
            const float distance = std::hypot(x - kX, y - kY);
            if (distance > 77) {
                return 0.0F;
            }
            const float turn = (std::atan2(y - kY, x - kX) / (2 * std::numbers::pi_v<float>) + 1) *
                               static_cast<float>(kRays.size());
            const auto ray = static_cast<std::size_t>(turn);
            // From the hollow (1) to the point of the ray (0), along a straight line.
            const float aside = std::abs(turn - static_cast<float>(ray) - 0.5F) * 2;
            const float point = kRays[ray % kRays.size()];
            const float edge = kHollow * point / (kHollow + (point - kHollow) * aside);
            return distance <= edge ? 1.0F : 0.0F;
        },
        [](float x, float y) {
            return mix({239, 222, 74}, {222, 198, 66}, 0.4F + 0.4F * streaks(x, y));
        });

    // The first word is the largest, like on the original.
    const std::size_t space = text.find(' ');
    const std::string first = capitals(text.substr(0, space));
    const std::string second = space == std::string::npos ? "" : capitals(text.substr(space + 1));
    constexpr float kAngle = -13;
    const engine::TrueTypeFont& font = assets_.signFont();
    letter(background_, font, first, {535, 88, 27, 122, Align::center, kAngle}, kCrimson);
    letter(background_, font, second, {541, 117, 20, 108, Align::center, kAngle}, kBlack);
}

// The plate hides the title of the original.
void EnhancementsBoard::paintTitle(const std::string& text) {
    constexpr Ellipse kPlate{260, 55, 169, 37, 9.5F};
    paintPlate(background_, kPlate, normal);
    const std::string words = capitals(text);
    const Lettering place{kPlate.x, kPlate.y, 33, 268, Align::center, kPlate.angle, 1.5F};
    for (float depth = 3; depth > 0; --depth) {
        letter(background_, assets_.signFont(), words, place, {8, 74, 82}, depth, depth);
    }
    letter(background_, assets_.signFont(), words, place, kWhite);
}

// The bulb of the animations, on the new burst.
void EnhancementsBoard::makeBulb() {
    Ellipse shadow = kBulbGlass;
    shadow.x += static_cast<float>(kBulb.x - kBulbPart.x) + 6;
    shadow.y += static_cast<float>(kBulb.y - kBulbPart.y) + 7;
    paint(
        background_, shadow.bounds(),
        [&](float x, float y) {
            return shadow.distance(x, y) <= 1 && kRoundHole.distance(x, y) <= 1 ? 0.75F : 0.0F;
        },
        [](float, float) { return Color{107, 90, 82}; });
    const IndexedImage& original = assets_.image("PRAMBIENT");
    const int width = original.width / kStates;
    bulb_ = makeButton(background_, kBulb, [&](IndexedImage& picture, int state) {
        Ellipse glass = kBulbGlass;
        glass.x -= static_cast<float>(kBulbPart.x);
        paint(picture, {0, 0, kBulb.width, kBulb.height}, glass.cover(),
              [&](float x, float y) {
                  return colorOf(original, state * width + kBulbPart.x + static_cast<int>(x),
                                 static_cast<int>(y));
              });
    });
}

const IndexedImage& EnhancementsBoard::switchRow(const Rect& area, const std::string& text) {
    IndexedImage& row = rows_[std::to_string(area.y) + ' ' + text];
    if (row.width != 0) {
        return row;
    }
    const IndexedImage& original = assets_.image("PRANNOUNCER");
    const int width = original.width / kStates;
    row = makeButton(background_, area, [&](IndexedImage& picture, int state) {
        const int left = area.width - kSwitchPart.width;
        const int top = area.height - kSwitchPart.height;  // On the line of the text.
        label(picture, assets_.signFont(), text, static_cast<float>(left), state);
        for (int y = 0; y < kSwitchPart.height; ++y) {
            for (int x = 0; x < kSwitchPart.width; ++x) {
                const Color color = colorOf(original, state * width + kSwitchPart.x + x,
                                            kSwitchPart.y + y);
                const float amount = switchCover(color) * (state == disabled ? 0.4F : 1.0F);
                Color& pixel = at(picture, left + x, top + y);
                pixel = mix(pixel, color, amount);
            }
        }
    });
    return row;
}

const IndexedImage& EnhancementsBoard::plateRow(const Rect& area, const std::string& text,
                                                const std::string& value) {
    IndexedImage& row = rows_[std::to_string(area.y) + ' ' + text + '\n' + value];
    if (row.width != 0) {
        return row;
    }
    row = makeButton(background_, area, [&](IndexedImage& picture, int state) {
        const auto left = static_cast<float>(area.width - kPlateWidth);
        const float middle = static_cast<float>(area.height) / 2 - 1;
        label(picture, assets_.signFont(), text, left, state);
        const auto capsule = [&](float shift) {
            return [=](float x, float y) {
                const float inside = std::clamp(x - shift, left + kPlateHalf + 1,
                                                left + kPlateWidth - kPlateHalf - 4);
                const float away = std::hypot(x - shift - inside, y - shift - middle);
                return away <= kPlateHalf ? 1.0F : 0.0F;
            };
        };
        const Rect whole{static_cast<int>(left), 0, kPlateWidth, area.height};
        const IndexedImage behind = picture;
        for (int depth = 3; depth > 0; --depth) {
            paint(picture, whole, capsule(static_cast<float>(depth)),
                  [](float, float) { return Color{74, 33, 16}; });
        }
        paint(picture, whole, capsule(0), [&](float x, float y) {
            const Color color = mix({222, 115, 41}, {181, 82, 24},
                                    ramp(y - middle + kPlateHalf, 2 * kPlateHalf));
            return lit(mix(color, {165, 74, 24}, 0.15F + 0.15F * streaks(x + area.x, y)), state);
        });
        letter(picture, assets_.signFont(), value,
               {left + kPlateWidth / 2.0F - 1, middle, 13, kPlateWidth - 20},
               lit(kYellow, state));
        if (state == disabled) {
            for (std::size_t index = 0; index < picture.colors.size(); ++index) {
                picture.colors[index] = mix(behind.colors[index], picture.colors[index], 0.4F);
            }
        }
    });
    return row;
}

}  // namespace minigolf::ui
