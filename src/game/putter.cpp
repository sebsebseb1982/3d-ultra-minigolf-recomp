// The putter: aiming, the two ways of shooting, and the input of a course.
#include "game/simulation.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace minigolf::game {
namespace {

constexpr float kInitialPower = 2.0F;
constexpr float kHighestPower = 18.0F;
constexpr double kPowerGrowth = 0.05;
constexpr float kSlowestStep = 0.05F;
constexpr float kSwingStep = 2.0F;
constexpr float kPowerOffset = 1.99F;
constexpr double kBarPowerScale = 1.8;
constexpr float kShotScale = -0.3F;  // Units per tick; away from the pointer.
constexpr float kMouseSpeedScale = 0.125F;
constexpr float kRealPowerScale = -2.0F;
constexpr std::uint32_t kHoldDuration = 30;
constexpr std::uint32_t kRealPuttingPause = 60;
constexpr float kAimDistance = 25.0F;  // Pixels.
constexpr float kRayLength = 1200.0F;
constexpr double kSmallestSide = 0.1;
constexpr int kPlacingDistance = 20;   // Pixels.
constexpr int kBarSwitch = 310;        // The bar is on the other side of the ball.
constexpr float kHighestBar = 16.0F;
constexpr std::uint32_t kOverviewCamera = 1;
constexpr std::uint32_t kTeeCamera = 2;
constexpr std::uint32_t kCameraNameDuration = 180;
constexpr int kCameraNameKey = 0x60;   // Number pad 0, with Shift.
constexpr int kPointerCenterX = 320;
constexpr int kPointerCenterY = 240;

// The distance estimate of FUN_0042e860.
int distanceEstimate(int x, int y) {
    x = std::abs(x);
    y = std::abs(y);
    return y < x ? x + y / 2 : y + x / 2;
}

// FUN_00425730: counts the sides crossed by a ray from the point, up, down,
// left or right, choosing one that meets no corner.
bool insideQuadrilateral(const std::array<ScreenPoint, 4>& corners, int x, int y) {
    const auto onRay = [x, y](int direction, const ScreenPoint& corner) {
        switch (direction) {
            case 0: return corner.x == x && corner.y <= y;
            case 1: return corner.x == x && corner.y >= y;
            case 2: return corner.y == y && corner.x <= x;
            default: return corner.y == y && corner.x >= x;
        }
    };
    int direction = 0;
    while (direction < 4 &&
           std::any_of(corners.begin(), corners.end(), [&](const ScreenPoint& corner) {
               return onRay(direction, corner);
           })) {
        ++direction;
    }
    const auto [left, right] = std::minmax_element(
        corners.begin(), corners.end(),
        [](const ScreenPoint& a, const ScreenPoint& b) { return a.x < b.x; });
    const auto [top, bottom] = std::minmax_element(
        corners.begin(), corners.end(),
        [](const ScreenPoint& a, const ScreenPoint& b) { return a.y < b.y; });
    if (x < left->x || x > right->x || y < top->y || y > bottom->y) {
        return false;
    }
    if (direction == 4) {
        return true;
    }
    bool inside = false;
    const ScreenPoint* previous = &corners.back();
    for (const ScreenPoint& corner : corners) {
        bool crossed = false;
        if (direction < 2) {
            if (std::min(corner.x, previous->x) < x && x < std::max(corner.x, previous->x)) {
                const int crossing = (corner.y - previous->y) * (x - previous->x) /
                                         (corner.x - previous->x) +
                                     previous->y;
                crossed = direction == 0 ? crossing <= y : y <= crossing;
            }
        } else if (std::min(corner.y, previous->y) < y && y < std::max(corner.y, previous->y)) {
            const int crossing = (corner.x - previous->x) * (y - previous->y) /
                                     (corner.y - previous->y) +
                                 previous->x;
            crossed = direction == 2 ? crossing <= x : x <= crossing;
        }
        inside = inside != crossed;
        previous = &corner;
    }
    return inside;
}

}  // namespace

bool Simulation::takePointerReset() noexcept { return std::exchange(pointerReset_, false); }

void Simulation::startTimer(std::uint32_t duration) {
    putter_.timerStart = clock_;
    putter_.timerDuration = duration;
}

bool Simulation::timerElapsed() const {
    return clock_ - putter_.timerStart >= putter_.timerDuration;
}

// Distance from the center of the ball to that of the putter at the impact.
float Simulation::restingDistance() const {
    return static_cast<float>(double{putterThickness_} * 0.5F + kBallRadius);
}

// FUN_0042e550.
void Simulation::resetPutter() {
    putter_.mode = Putter::Mode::overview;
    putter_.phase = Putter::Phase::idle;
    startTimer(0);
    putter_.barLeft = 0;
    putter_.barRight = 0;
    startObject_ = 0;
}

// FUN_0042e580.
void Simulation::startTurn() {
    putter_.realPutting =
        !settings_.players[static_cast<std::size_t>(players_.current)].barControl;
    // The first player of a course sees it from above before playing.
    bool started = camera_ != kOverviewCamera;
    for (int number = 1; number <= players_.count; ++number) {
        started = started || (players_[number].active && players_[number].strokes != 0);
    }
    putter_.mode = started ? Putter::Mode::waitRelease : Putter::Mode::overview;
    putter_.phase = Putter::Phase::aiming;
    putter_.flags = 0;
    putter_.mouseX = static_cast<float>(mouseX_);
    putter_.mouseY = static_cast<float>(mouseY_);
    putter_.power = kInitialPower;
    putter_.powerStep = 0;
    cursor_ = Cursor::arrow;
}

void Simulation::updateInput(const Input& input, bool menuUsed) {
    mouseX_ = input.mouse.x;
    mouseY_ = input.mouse.y;
    inputTime_ = input.milliseconds;
    // FUN_00412450: clicks reported to the scripts, which clear them.
    if (input.mouse.leftClicked()) {
        flags_ |= kLeftClick;
    }
    if (input.mouse.rightClicked()) {
        flags_ |= kRightClick;
    }
    if (input.key == kCameraNameKey && input.shift) {
        cameraNameShown_ = true;
        cameraNameTick_ = clock_;
    }
    if (cameraNameShown_ && clock_ - cameraNameTick_ >= kCameraNameDuration) {
        cameraNameShown_ = false;
    }
    updatePutter(input, menuUsed);
}

// FUN_0042e860.
void Simulation::updatePutter(const Input& input, bool menuUsed) {
    const Mouse& mouse = input.mouse;
    if (menuUsed) {
        if (putter_.mode == Putter::Mode::ready) {
            putter_.mode = Putter::Mode::waitRelease;
        }
        return;
    }
    putter_.flags = 0;
    hidePowerBar();
    if (players_.state != TurnState::aiming && players_.state != TurnState::rolling) {
        return;
    }
    if (putter_.phase == Putter::Phase::idle) {
        if (cursor_ == Cursor::hidden && timerElapsed()) {
            pointerReset_ = true;
            cursor_ = Cursor::arrow;
        }
        return;
    }
    if (putter_.mode == Putter::Mode::overview) {
        if (mouse.left || mouse.right || input.key != 0) {
            selectCamera(kTeeCamera);
            tracking_ = true;
            putter_.mode = Putter::Mode::waitRelease;
        }
        return;
    }
    const Ball& target = currentBall();
    if (!project(target.position, kBallRadius * 2, putter_.ball)) {
        putter_.ball = {};
    }
    const int distance = distanceEstimate(putter_.ball.x - mouse.x, putter_.ball.y - mouse.y);
    if (putter_.phase == Putter::Phase::aiming && putter_.mode == Putter::Mode::ready &&
        startObject_ != 0 && players_.active().strokes == 0 && distance < kPlacingDistance &&
        mouse.y <= putter_.ball.y) {
        cursor_ = Cursor::hand;
        putter_.phase = Putter::Phase::placing;
    }
    if (putter_.phase == Putter::Phase::placing) {
        if (mouse.left) {
            placeOnTee(mouse);
        } else if (distance >= kPlacingDistance) {
            cursor_ = Cursor::arrow;
            putter_.phase = Putter::Phase::aiming;
            putter_.mode = Putter::Mode::waitRelease;
        }
    } else if (target.has(Ball::kResting) &&
               !target.has(Ball::kHidden | 8 | Ball::kFrozen)) {
        if (putter_.realPutting) {
            updateRealPutting(mouse);
        } else {
            updateBarControl(mouse);
        }
    } else if (putter_.mode == Putter::Mode::ready && putter_.phase != Putter::Phase::swing) {
        restartAiming();
    }
}

// FUN_0042eca0.
void Simulation::captureMouse(const Mouse& mouse) {
    putter_.mouseX = static_cast<float>(mouse.x);
    putter_.mouseY = static_cast<float>(mouse.y);
    if (settings_.preciseAim) {
        putter_.mouseX += mouse.offsetX;
        putter_.mouseY += mouse.offsetY;
    }
    putter_.power = kInitialPower;
    putter_.powerStep = 0;
}

// FUN_0042ecd0.
void Simulation::restartAiming() {
    putter_.power = kInitialPower;
    putter_.powerStep = 0;
    putter_.computerPower = 0;
    putter_.mode = Putter::Mode::waitRelease;
    putter_.phase = Putter::Phase::aiming;
    cursor_ = Cursor::arrow;
}

// FUN_0042ed50.
void Simulation::updateBarControl(const Mouse& mouse) {
    if (putter_.mode == Putter::Mode::waitRelease) {
        if (!mouse.left && !mouse.right) {
            putter_.mode = Putter::Mode::ready;
            putter_.phase = Putter::Phase::aiming;
            putter_.computerPower = 0;
        }
    } else if (putter_.phase == Putter::Phase::aiming) {
        captureMouse(mouse);
        if (mouse.left) {
            putter_.phase = Putter::Phase::power;
        }
    } else if (putter_.phase == Putter::Phase::power || putter_.phase == Putter::Phase::holding) {
        if (!mouse.left && putter_.computerPower == 0) {
            putter_.releasedPower = putter_.power;
            putter_.phase = Putter::Phase::swing;
        }
    } else if (putter_.phase == Putter::Phase::cancel && !mouse.left) {
        restartAiming();
    }
    ScreenPoint place;
    if (project(currentBall().position, 1, place) && place.x > -501 && place.x < 1141 &&
        place.y > -501 && place.y < 981) {
        orientPutter();
        showPowerBar();
    }
}

bool Simulation::startComputerShot(float mouseX, float mouseY, float power) {
    if (putter_.mode != Putter::Mode::ready || putter_.phase != Putter::Phase::aiming ||
        putter_.realPutting || players_.state != TurnState::aiming) {
        return false;
    }
    putter_.mouseX = mouseX;
    putter_.mouseY = mouseY;
    putter_.power = kInitialPower;
    putter_.powerStep = 0;
    putter_.computerPower = std::clamp(power, kInitialPower, kHighestPower);
    putter_.phase = Putter::Phase::power;
    return true;
}

std::vector<float> Simulation::barPowers() {
    std::vector<float> powers;
    for (float power = kInitialPower;;) {
        power += std::clamp(static_cast<float>((double{power} - 1.0F) * kPowerGrowth),
                            kSlowestStep, 1.0F);
        if (power > kHighestPower) {
            return powers;
        }
        powers.push_back(power);
    }
}

// FUN_0042f030.
void Simulation::updateRealPutting(const Mouse& mouse) {
    if (putter_.mode == Putter::Mode::waitRelease) {
        if (mouse.left || mouse.right) {
            return;
        }
        putter_.phase = Putter::Phase::aiming;
        putter_.mode = Putter::Mode::ready;
    }
    if (putter_.phase == Putter::Phase::aiming) {
        captureMouse(mouse);
        if (mouse.leftClicked()) {
            const float x = static_cast<float>(putter_.ball.x) - putter_.mouseX;
            const float y = static_cast<float>(putter_.ball.y) - putter_.mouseY;
            const auto distance = static_cast<float>(std::sqrt(double{x} * x + double{y} * y));
            putter_.directionX = x;
            putter_.directionY = y;
            if (distance != 0) {
                putter_.directionX = x * (1.0F / distance);
                putter_.directionY = y * (1.0F / distance);
                mouseTrail_.enable( kPointerCenterX, kPointerCenterY, inputTime_);
                cursor_ = Cursor::hidden;
                pointerReset_ = true;
                putter_.phase = Putter::Phase::power;
            }
        }
    } else if (putter_.phase == Putter::Phase::power) {
        cursor_ = Cursor::hidden;
        if (mouse.leftClicked()) {
            mouseTrail_.disable();
            pointerReset_ = true;
            restartAiming();
        } else {
            float x = 0;
            float y = 0;
            putter_.powerStep =
                mouseTrail_.velocity(x, y)
                    ? static_cast<float>(-(double{putter_.directionX} * x +
                                           double{putter_.directionY} * y) *
                                         kMouseSpeedScale)
                    : 0;
        }
    }
    orientPutter();
    showPowerBar();
}

// FUN_0042e630: drags the ball before the first shot.
void Simulation::placeOnTee(const Mouse& mouse) {
    if (startObject_ == 0) {
        return;
    }
    const auto outline = teeOutline();
    if (!outline) {
        return;
    }
    putter_.flags |= Putter::kTeeOutline;
    if (!insideQuadrilateral(*outline, mouse.x, mouse.y)) {
        return;
    }
    Vec3 nearby;
    if (!unproject(mouse.x, mouse.y, putter_.ball.depth, nearby)) {
        return;
    }
    Ball& target = currentBall();
    const Plane surface =
        planeThrough(target.position, target.rests[target.restIndex].normal);
    const Vec3 ray = withLength(nearby - data_.cameras[camera_].position, kRayLength);
    Vec3 position;
    if (!intersectSegment(surface, nearby, ray + nearby, position) &&
        !intersectSegment(surface, -ray + nearby, nearby, position)) {
        position = target.position;
    }
    moveRestingBall(target, position);
}

std::optional<std::array<ScreenPoint, 4>> Simulation::teeOutline() const {
    if (startObject_ == 0 || startObject_ >= geometry_.objects().size()) {
        return std::nullopt;
    }
    const Geometry::Object& shape = geometry_.objects()[startObject_];
    if (shape.triangleCount != 2) {
        return std::nullopt;
    }
    const auto& first = geometry_.triangles()[shape.firstTriangle].vertices;
    const auto& second = geometry_.triangles()[shape.firstTriangle + 1].vertices;
    for (std::size_t i = 0; i < 3; ++i) {
        for (std::size_t j = 0; j < 3; ++j) {
            if (first[(i + 2) % 3] != second[j] || second[(j + 2) % 3] != first[i]) {
                continue;
            }
            const std::uint16_t corners[] = {second[j], second[(j + 1) % 3], first[i],
                                             first[(i + 1) % 3]};
            std::array<ScreenPoint, 4> outline;
            for (std::size_t corner = 0; corner < outline.size(); ++corner) {
                if (!project(placeObjectPoint(data_.objects[startObject_],
                                              geometry_.vertices()[corners[corner]]),
                             1, outline[corner])) {
                    return std::nullopt;
                }
            }
            return outline;
        }
    }
    return std::nullopt;
}

// FUN_0042ebf0.
void Simulation::hidePowerBar() {
    hideModel(putter_.barLeft);
    hideModel(putter_.barRight);
}

// FUN_0042f270.
void Simulation::showPowerBar() {
    if (putter_.realPutting ||
        !settings_.players[static_cast<std::size_t>(players_.current)].powerBar) {
        return;
    }
    const std::uint32_t index =
        putter_.ball.x < kBarSwitch ? putter_.barRight : putter_.barLeft;
    if (index == 0) {
        return;
    }
    CourseModel& bar = data_.models[index];
    auto state = static_cast<std::int32_t>(bar.stateCount);
    if (putter_.phase != Putter::Phase::cancel) {
        const float power =
            std::clamp((putter_.phase < Putter::Phase::swing ? putter_.power
                                                             : putter_.releasedPower) -
                           kInitialPower,
                       0.0F, kHighestBar);
        const int shown =
            truncate((double(bar.stateCount - 3) * power + 8.0) * 0.0625) + 2;
        --state;
        if (shown < state) {
            state = std::max(shown, 2);
        }
    }
    bar.position = currentBall().position;
    bar.flags |= CourseModel::kPositioned;
    setModelState(bar, state);
}

// FUN_0042e230: a vector of the given length along the ground, from the ball
// toward a point of the frame. The original rounds it to a pixel near the ball,
// which makes the putter turn by steps of up to 3 degrees.
Vec3 Simulation::aimDirection(float mouseX, float mouseY, float distance) {
    const Vec3 fallback{0, distance, 0};
    const Ball& target = currentBall();
    const bool precise = settings_.preciseAim;
    const float ballX = precise ? putter_.ball.exactX : static_cast<float>(putter_.ball.x);
    const float ballY = precise ? putter_.ball.exactY : static_cast<float>(putter_.ball.y);
    const float x = mouseX - ballX;
    const float y = mouseY - ballY;
    const auto pixels = static_cast<float>(std::sqrt(double{x} * x + double{y} * y));
    if (pixels == 0) {
        return fallback;
    }
    const double scale = double{kAimDistance} / pixels;
    const float aimX = static_cast<float>(x * scale) + ballX;
    const float aimY = static_cast<float>(scale * y) + ballY;
    Vec3 nearby;
    if (!unproject(precise ? aimX : truncate(aimX), precise ? aimY : truncate(aimY),
                   putter_.ball.depth, nearby)) {
        return fallback;
    }
    const Plane surface =
        planeThrough(target.position, target.rests[target.restIndex].normal);
    const Vec3 ray = withLength(nearby - data_.cameras[camera_].position, kRayLength);
    Vec3 aimed;
    if (!intersectSegment(surface, nearby, ray + nearby, aimed) &&
        !intersectSegment(surface, -ray + nearby, nearby, aimed)) {
        aimed = target.position;
    }
    const Vec3 direction = aimed - target.position;
    return length(direction) != 0 ? withLength(direction, distance) : fallback;
}

Vec3 Simulation::shotVelocity(float mouseX, float mouseY, float power) {
    return aimDirection(mouseX, mouseY, power * kShotScale);
}

// FUN_0042f380.
void Simulation::orientPutter() {
    const Ball& target = currentBall();
    const Vec3 normal = target.rests[target.restIndex].normal;
    const Vec3 direction = aimDirection(putter_.mouseX, putter_.mouseY, 1.0F);
    Vec3 side = cross(direction, normal);
    if (!(length(side) > kSmallestSide)) {
        return;
    }
    side = withLength(side, 1.0);
    putter_.orientation.m = {direction.x, side.x,      direction.y, side.y, normal.x,
                             normal.y,    direction.z, side.z,      normal.z};
    putter_.flags |= Putter::kShown;
    if (putter_.phase == Putter::Phase::aiming &&
        settings_.players[static_cast<std::size_t>(players_.current)].aimLine) {
        putter_.flags |= Putter::kAimLine;
    }
}

// FUN_0042ec60.
void Simulation::tickPutter() {
    if ((players_.state != TurnState::aiming && players_.state != TurnState::rolling) ||
        putter_.mode != Putter::Mode::ready) {
        return;
    }
    if (putter_.realPutting) {
        tickRealPutting();
    } else {
        tickBarControl();
    }
}

// FUN_0042ee40.
void Simulation::tickBarControl() {
    switch (putter_.phase) {
        case Putter::Phase::power:
            putter_.powerStep =
                std::clamp(static_cast<float>((double{putter_.power} - 1.0F) * kPowerGrowth),
                           kSlowestStep, 1.0F);
            putter_.power += putter_.powerStep;
            if (putter_.computerPower != 0 && putter_.power >= putter_.computerPower) {
                putter_.computerPower = 0;
                putter_.releasedPower = putter_.power;
                putter_.phase = Putter::Phase::swing;
            } else if (putter_.power > kHighestPower) {
                putter_.power = kHighestPower;
                putter_.powerStep = -1.0F;
                putter_.phase = Putter::Phase::holding;
                startTimer(kHoldDuration);
            }
            break;
        case Putter::Phase::holding:
            if (timerElapsed()) {
                startTimer(kHoldDuration);
                putter_.phase = Putter::Phase::cancel;
            }
            break;
        case Putter::Phase::swing:
            putter_.power -= kSwingStep;
            if (putter_.power < restingDistance()) {
                shoot(currentBall(),
                      shotVelocity(putter_.mouseX, putter_.mouseY,
                                   static_cast<float>((double{putter_.releasedPower} -
                                                       kPowerOffset) *
                                                      kBarPowerScale)));
                putter_.phase = Putter::Phase::idle;
                putter_.power = restingDistance();
                startTimer(0);
                hidePowerBar();
            }
            break;
        case Putter::Phase::cancel:
            if (timerElapsed()) {
                restartAiming();
            }
            break;
        default: break;
    }
}

// FUN_0042f1c0.
void Simulation::tickRealPutting() {
    if (putter_.phase != Putter::Phase::power) {
        return;
    }
    putter_.power += putter_.powerStep;
    if (putter_.power > restingDistance()) {
        return;
    }
    putter_.power = restingDistance();
    const float power = putter_.powerStep * kRealPowerScale;
    if (power != 0) {
        shoot(currentBall(), shotVelocity(putter_.mouseX, putter_.mouseY, power));
        hidePowerBar();
        mouseTrail_.disable();
        putter_.phase = Putter::Phase::idle;
        startTimer(kRealPuttingPause);
    }
}

}  // namespace minigolf::game
