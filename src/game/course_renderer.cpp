#include "game/course_renderer.hpp"

#include "core/translation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <stdexcept>

namespace minigolf::game {
namespace {

using engine::Font;
using engine::Screen;

constexpr int kWidth = static_cast<int>(Screen::kWidth);
constexpr int kHeight = static_cast<int>(Screen::kHeight);
constexpr int kBallSide = 48;
constexpr std::size_t kBallFrameSize = std::size_t{kBallSide} * kBallSide;
constexpr int kBallFrames = 78;
constexpr int kFarthestBall = 500;  // Pixels outside the frame.

// Rolling frames: 60 around one axis, then 18 around the other.
constexpr int kSideFrames = 0x3c;
constexpr int kLastFrame = 0x4d;
constexpr int kFastestRoll = 8;

constexpr double kTrailSpeed = 1.0;
constexpr std::uint32_t kTrailDuration = 4;  // Ticks.

constexpr int kStatusBallX = 0x0f;
constexpr int kStatusTextX = 0x1e;
constexpr int kStatusBottom = 0x1db;
constexpr int kStatusBallSize = 20;
constexpr int kStatusBallFrame = 7;
constexpr int kCameraNameBottom = 0x1d6;

constexpr std::size_t kRealPutter = 0;
constexpr std::size_t kBarPutter = 4;

Screen::Point toPoint(const ScreenPoint& point) { return {point.x, point.y, point.depth}; }

}  // namespace

SharedGraphics::SharedGraphics(const engine::ResourceManager& resources)
    : balls(resources.read("BALLS.RAW")),
      putter(resources.read("P0.MOD")),
      smallFont(resources.read("FONT1.FNX")),
      largeFont(resources.read("FONT2.FNX")) {
    if (balls.size() != kBallFrames * kBallFrameSize) {
        throw std::runtime_error("Unexpected BALLS.RAW size");
    }
    // Index 0xff surrounds the balls: only what precedes and follows them on
    // each row becomes transparent.
    for (auto row = balls.begin(); row != balls.end(); row += kBallSide) {
        const auto end = row + kBallSide;
        const auto isBall = [](std::uint8_t pixel) { return pixel != 0xff; };
        const auto first = std::find_if(row, end, isBall);
        std::fill(row, first, std::uint8_t{0});
        const auto last = std::find_if(std::make_reverse_iterator(end),
                                       std::make_reverse_iterator(first), isBall);
        std::fill(last.base(), end, std::uint8_t{0});
    }
    if (putter.shading().size() != putter.triangles().size()) {
        throw std::runtime_error("P0.MOD has no materials");
    }
}

float SharedGraphics::putterThickness() const {
    const Box& box = putter.objects().front().box;
    return static_cast<float>(double{box.high.x} - box.low.x);
}

// Entries 0, 15 and 16 of the table at 0x454060 (FUN_00401cf0).
NamedColors::NamedColors(const Palette& palette)
    : black(nearestColor(palette, {0, 0, 0})),
      yellow(nearestColor(palette, {0xff, 0xff, 0})),
      white(nearestColor(palette, {0xff, 0xff, 0xff})) {}

void drawBallImage(Screen& screen, const SharedGraphics& graphics,
                   std::span<const std::uint8_t> colors, const ScreenPoint& center, int size,
                   int frame, Screen::Pattern pattern) {
    if (center.x <= -kFarthestBall - 1 || center.x >= kWidth + kFarthestBall + 1 ||
        center.y <= -kFarthestBall - 1 || center.y >= kHeight + kFarthestBall + 1) {
        return;
    }
    size = std::max(size, 1);
    const std::size_t index = static_cast<std::size_t>(std::clamp(frame, 0, kBallFrames - 1));
    screen.drawSquare(std::span(graphics.balls).subspan(index * kBallFrameSize, kBallFrameSize),
                      kBallSide, colors, center.x - (size >> 1), center.y - (size >> 1), size,
                      center.depth, pattern);
}

CourseRenderer::CourseRenderer(engine::Course& files, const SharedGraphics& graphics,
                               Simulation& course)
    : files_(files),
      graphics_(graphics),
      course_(course),
      palette_(files.palette()),
      colors_(palette_) {
    if (files.scene().models().size() + 1 != course.data().models.size()) {
        throw std::logic_error("The scene is not that of the course");
    }
}

void CourseRenderer::setBrightness(int brightness) {
    palette_ = files_.palette();
    applyGamma(palette_, brightness * 0.02);
    colors_ = NamedColors(palette_);
}

void CourseRenderer::render(Screen& screen) {
    files_.drawBackground(screen, course_.camera());
    drawModels(screen);
    drawCameraName(screen);
    if ((course_.putter().flags & Putter::kTeeOutline) != 0) {
        drawTeeOutline(screen);
    }
    drawPutter(screen);
    // FUN_0041f030: the ball of the current player comes last.
    const PlayerTable& players = course_.players();
    for (int number = 1; number <= players.count; ++number) {
        if (number != players.current && players[number].active) {
            drawBall(screen, course_.ball(number));
        }
    }
    if (players.current != 0) {
        drawBall(screen, course_.currentBall());
    }
    drawStatus(screen);
}

// FUN_004224e0.
void CourseRenderer::drawModels(Screen& screen) {
    for (const std::size_t index : files_.scene().drawOrder()) {
        drawModel(screen, index);
    }
}

// FUN_00421ea0.
void CourseRenderer::drawModel(Screen& screen, std::size_t index) {
    const CourseModel& model = course_.data().models[index + 1];
    if ((model.flags & CourseModel::kVisible) == 0 || model.state < 2 ||
        ((model.flags & CourseModel::kOptional) != 0 && !course_.settings().optionalModels)) {
        return;
    }
    const engine::SceneView* view =
        files_.scene().findView(files_.scene().models()[index], course_.camera());
    if (view == nullptr || view->image == 0) {
        return;
    }
    const BmxFile& images = *files_.sprites(view->image);
    const BmxFile* depths = files_.sprites(view->depth);
    const std::size_t state = model.state - 2;
    const BmxEntry& entry = images.entries().at(state);
    if ((model.flags & CourseModel::kPositioned) == 0) {
        screen.drawAt(images, state, depths, entry.x, entry.y);
        return;
    }
    ScreenPoint place;
    if (!course_.project(model.position, static_cast<float>(model.scale), place)) {
        return;
    }
    const int offsetX = entry.x - (model.width >> 1);
    const int offsetY = entry.y - (model.height >> 1);
    if (depths != nullptr) {
        screen.drawAt(images, state, depths, place.x + offsetX, place.y + offsetY);
        return;
    }
    if (place.size != 0 && model.width != 0) {
        const double factor = double{place.size} / model.width;
        screen.drawScaled(images, state, place.x + truncate(offsetX * factor),
                          place.y + truncate(offsetY * factor), truncate(entry.width * factor),
                          truncate(entry.height * factor));
        return;
    }
    const auto keepInside = [](int position, int size, int limit) {
        return position < 0 ? 0 : std::min(position, limit - size);
    };
    screen.drawAt(images, state, nullptr, keepInside(place.x + offsetX, entry.width, kWidth),
                  keepInside(place.y + offsetY, entry.height, kHeight));
}

// FUN_0040f910.
void CourseRenderer::drawCameraName(Screen& screen) {
    if (!course_.showsCameraName()) {
        return;
    }
    const std::string name = course_.data().cameraName(course_.camera());
    const Font& font = graphics_.smallFont;
    font.draw(screen, (kWidth - font.width(name, Font::kShadow)) >> 1,
              kCameraNameBottom - font.height(), name, Font::kShadow, colors_.white,
              colors_.black);
}

void CourseRenderer::drawTeeOutline(Screen& screen) {
    const auto outline = course_.teeOutline();
    if (!outline) {
        return;
    }
    const ScreenPoint* previous = &outline->back();
    for (const ScreenPoint& corner : *outline) {
        screen.drawLine(toPoint(*previous), toPoint(corner), colors_.yellow, false);
        previous = &corner;
    }
}

// FUN_0042f4d0 and FUN_00413d10.
void CourseRenderer::drawPutter(Screen& screen) {
    const Putter& putter = course_.putter();
    if ((putter.flags & Putter::kShown) == 0) {
        return;
    }
    const std::vector<ScreenPoint> line = course_.aimLine();
    for (std::size_t index = 1; index < line.size(); ++index) {
        screen.drawLine(toPoint(line[index - 1]), toPoint(line[index]), colors_.white, true);
    }

    const Geometry& shape = graphics_.putter;
    const auto& m = putter.orientation.m;
    const Vec3 offset = withLength({m[0], m[2], m[6]}, putter.power) +
                        course_.currentBall().position;
    const Vec3 light = withLength({1, -1, -1}, 1.0);
    const Vec3& eye = course_.data().cameras[course_.camera()].position;
    const auto colors =
        remapTable(files_.colorTables(), putter.realPutting ? kRealPutter : kBarPutter);
    for (std::size_t index = 0; index < shape.triangles().size(); ++index) {
        const Geometry::Triangle& triangle = shape.triangles()[index];
        const Vec3 normal = transform(triangle.plane.normal, putter.orientation);
        std::array<Screen::Point, 3> corners;
        bool visible = true;
        for (std::size_t corner = 0; corner < corners.size() && visible; ++corner) {
            const Vec3 point =
                offset + transform(shape.vertices()[triangle.vertices[corner]], putter.orientation);
            ScreenPoint projected;
            visible = (corner != 0 || !(dot(point - eye, normal) > 0)) &&
                      course_.project(point, 1, projected);
            corners[corner] = toPoint(projected);
        }
        if (!visible) {
            continue;
        }
        const double diffuse = dot(normal, light);
        const double shade =
            shape.shading()[index] == 1 ? diffuse * 64.0 + 128.0 : diffuse * 16.0 + 16.0;
        screen.fillTriangle(corners, colors[static_cast<std::uint8_t>(truncate(shade))],
                            Screen::Pattern::showThrough);
    }
}

// FUN_00414bf0.
void CourseRenderer::drawBall(Screen& screen, Ball& ball) {
    ScreenPoint place;
    if (ball.has(Ball::kHidden | 8) ||
        !course_.project(ball.position, kBallRadius * 2, place)) {
        return;
    }
    const int x = place.x - ball.lastX;
    const int y = place.y - ball.lastY;
    if (!ball.has(Ball::kFrozen) && (x != 0 || y != 0)) {
        const int step = std::min(std::abs(x) / 2 + 1, kFastestRoll);
        const bool sideways = ball.frame < kSideFrames;
        if (std::abs(y * 2) < std::abs(x)) {
            if (!sideways) {
                ball.frame = x > 0 ? 0x1f : 0x1d;
            } else {
                ball.frame = (ball.frame + (x > 0 ? step : kSideFrames - step)) % kSideFrames;
            }
        } else if (y > 0) {
            ball.frame = sideways ? 0x44 : ball.frame - 1;
            if (ball.frame < kSideFrames) {
                ball.frame = kLastFrame;
            }
        } else {
            ball.frame = sideways ? 0x46 : ball.frame + 1;
            if (ball.frame > kLastFrame) {
                ball.frame = kSideFrames;
            }
        }
    }
    if (const auto shadow = course_.ballShadow(ball)) {
        for (std::size_t index = 1; index < shadow->size(); ++index) {
            const std::size_t next = index + 1 < shadow->size() ? index + 1 : 1;
            screen.fillTriangle({toPoint((*shadow)[0]), toPoint((*shadow)[index]),
                                 toPoint((*shadow)[next])},
                                colors_.black, Screen::Pattern::solid);
        }
    }
    drawTrail(screen, ball, place);
    // The ball about to be played shows through what hides it.
    const bool played = ball.has(Ball::kResting) && !ball.has(Ball::kHoled | Ball::kFrozen) &&
                        ball.index == course_.players().current;
    drawBallImage(screen, graphics_,
                  remapTable(files_.colorTables(), static_cast<std::size_t>(ball.color)), place,
                  truncate(place.size), ball.frame,
                  played ? Screen::Pattern::showThrough : Screen::Pattern::solid);
    ball.lastX = place.x;
    ball.lastY = place.y;
}

// FUN_00414af0.
void CourseRenderer::drawTrail(Screen& screen, Ball& ball, const ScreenPoint& place) {
    if (!course_.settings().ballTrail || ball.has(Ball::kNotMoving) ||
        !(length(ball.velocity) > kTrailSpeed)) {
        return;
    }
    const auto colors = remapTable(files_.colorTables(), static_cast<std::size_t>(ball.color));
    for (std::size_t count = 0; count < ball.trail.size(); ++count) {
        auto& point = ball.trail[(ball.trailNext + count) % ball.trail.size()];
        if (!point) {
            continue;
        }
        if (point->tick + kTrailDuration < course_.ticks()) {
            point.reset();
        } else {
            drawBallImage(screen, graphics_, colors, point->place, truncate(point->place.size),
                          point->frame, Screen::Pattern::halved);
        }
    }
    ball.trail[ball.trailNext] = Ball::TrailPoint{place, ball.frame, course_.ticks()};
    ball.trailNext = (ball.trailNext + 1) % ball.trail.size();
}

void CourseRenderer::drawCentered(Screen& screen, const Font& font, const std::string& text) {
    font.draw(screen, (kWidth - font.width(text, Font::kShadow)) >> 1,
              (kHeight - font.height()) >> 1, text, Font::kShadow, colors_.white, colors_.black);
}

// FUN_0040db50.
void CourseRenderer::drawStatus(Screen& screen) {
    const PlayerTable& players = course_.players();
    if (players.current == 0) {
        return;
    }
    const Player& player = players.active();
    char result[32];
    if (players.mode == GameMode::time) {
        std::snprintf(result, sizeof result, "-%u:%02u", static_cast<unsigned>(player.seconds / 60),
                      static_cast<unsigned>(player.seconds % 60));
    } else {
        std::snprintf(result, sizeof result, "-%u", static_cast<unsigned>(player.total()));
    }
    const Font& font = graphics_.smallFont;
    const int top = kStatusBottom - font.height();
    drawBallImage(screen, graphics_,
                  remapTable(files_.colorTables(), static_cast<std::size_t>(player.color)),
                  {kStatusBallX, (font.height() >> 1) + top, 0, 0}, kStatusBallSize,
                  kStatusBallFrame, Screen::Pattern::solid);
    font.draw(screen, kStatusTextX, top, player.name + result, Font::kShadow, colors_.white,
              colors_.black);
    if ((course_.flags() & Simulation::kPlayerName) != 0) {
        drawCentered(screen, graphics_.largeFont, player.name);
    } else if ((course_.flags() & Simulation::kPenalty) != 0) {
        drawCentered(screen, graphics_.largeFont, translateGameText("@text.penalty", "Penalty Stroke"));
    }
}

}  // namespace minigolf::game
