#pragma once

#include "core/bmx.hpp"
#include "core/palette.hpp"
#include "engine/course.hpp"
#include "engine/font.hpp"
#include "engine/resource.hpp"
#include "engine/screen.hpp"
#include "game/geometry.hpp"
#include "game/simulation.hpp"

#include <array>
#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace minigolf::game {

// Pictures and fonts used on every course.
struct SharedGraphics {
    explicit SharedGraphics(const engine::ResourceManager& resources);

    // Length of the putter from the ball to its back, which the simulation
    // needs (see Simulation::Simulation).
    float putterThickness() const;

    std::vector<std::uint8_t> balls;  // Frames of a rolling ball, 48x48 each.
    Geometry putter;
    engine::Font smallFont;
    engine::Font largeFont;
};

// Colors that the original looks up in the palette of each course.
struct NamedColors {
    explicit NamedColors(const Palette& palette);

    std::uint8_t black;
    std::uint8_t yellow;
    std::uint8_t white;
};

// Draws a ball of the given diameter, centered on a point (FUN_004149a0).
void drawBallImage(engine::Screen& screen, const SharedGraphics& graphics,
                   std::span<const std::uint8_t> colors, const ScreenPoint& center, int size,
                   int frame, engine::Screen::Pattern pattern);

// Draws a course being played, like FUN_00407710.
class CourseRenderer {
public:
    // All the arguments must outlive the renderer.
    CourseRenderer(engine::Course& files, const SharedGraphics& graphics, Simulation& course);

    // brightness: setting of the game, 50 by default.
    const Palette& palette() const noexcept { return palette_; }
    void setBrightness(int brightness);

    // Updates the animation of rolling balls too: call once per frame.
    void render(engine::Screen& screen);
    // Putter made of metal, else of plastic.
    void setMetalPutter(bool metal) noexcept { metalPutter_ = metal; }

private:
    void drawModels(engine::Screen& screen);
    void drawModel(engine::Screen& screen, std::size_t index);
    void drawCameraName(engine::Screen& screen);
    void drawPutter(engine::Screen& screen);
    void drawBall(engine::Screen& screen, Ball& ball);
    void drawTrail(engine::Screen& screen, Ball& ball, const ScreenPoint& place);
    void drawTeeOutline(engine::Screen& screen);
    void drawStatus(engine::Screen& screen);
    void drawCentered(engine::Screen& screen, const engine::Font& font, const std::string& text);

    engine::Course& files_;
    const SharedGraphics& graphics_;
    Simulation& course_;
    Palette palette_;
    NamedColors colors_;
    bool metalPutter_ = true;
};

}  // namespace minigolf::game
